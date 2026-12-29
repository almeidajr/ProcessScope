// Compares live Monitoring Observations with Windows reference readings. See accuracy.md.
#include "collection.h"
#include "monitoring.h"
#include "snapshot.h"
#include <Windows.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <print>
#include <psapi.h>
#include <ranges>
#include <ratio>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
#include <vector>
#include <wil/resource.h>
#include <wil/stl.h>
#include <wil/token_helpers.h>
#include <wil/win32_helpers.h>

namespace
{
using namespace std::chrono_literals;

void require(bool is_satisfied, const char* operation)
{
    if (!is_satisfied)
    {
        throw std::system_error{static_cast<int>(GetLastError()), std::system_category(), operation};
    }
}

struct child_process
{
    std::string_view role;
    wil::unique_handle process;
    DWORD pid = 0;
};

// Windows closes the only handle to this job, which ends every child, however the probe ends.
auto create_job() -> wil::unique_handle
{
    wil::unique_handle job{CreateJobObjectW(nullptr, nullptr)};
    require(!!job, "CreateJobObject");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    require(SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)) != FALSE,
            "SetInformationJobObject");
    return job;
}

auto start_child(HANDLE job, std::string_view role) -> child_process
{
    const auto path = wil::GetModuleFileNameW<std::wstring>();
    auto command = L"accuracy child " + std::wstring{role.begin(), role.end()};
    STARTUPINFOW startup{.cb = sizeof(startup)};
    wil::unique_process_information info;
    require(CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW,
                           nullptr, nullptr, &startup, &info) != FALSE,
            "CreateProcess");
    if (AssignProcessToJobObject(job, info.hProcess) == FALSE)
    {
        const auto error = GetLastError();
        TerminateProcess(info.hProcess, 1);
        SetLastError(error);
        require(false, "AssignProcessToJobObject");
    }
    require(ResumeThread(info.hThread) != static_cast<DWORD>(-1), "ResumeThread");
    return {
        .role = role, .process = wil::unique_handle{std::exchange(info.hProcess, nullptr)}, .pid = info.dwProcessId};
}

[[noreturn]] void spin()
{
    for (volatile std::uint64_t value = 0;;)
    {
        value = value + 1;
    }
}

// shortcut: relies on Windows 11 to spread one process over all processor groups, set affinities to test older ones.
[[noreturn]] void spin_on(std::uint32_t threads)
{
    std::vector<std::jthread> others;
    for (std::uint32_t i = 1; i < threads; ++i)
    {
        others.emplace_back(&spin);
    }
    spin();
}

[[noreturn]] void run_child(std::string_view role)
{
    constexpr std::array roles{std::string_view{"sleeping"}, std::string_view{"single"}, std::string_view{"multi"},
                               std::string_view{"kernel"}};
    // A different size for each role exposes a value taken from another child's record.
    const auto size = static_cast<std::size_t>(std::ranges::find(roles, role) - roles.begin() + 1) * 8 * 1024 * 1024;
    const std::vector<std::byte> touched(size, std::byte{1});
    if (role == "single")
    {
        spin();
    }
    if (role == "multi")
    {
        spin_on(4);
    }
    if (role == "saturating")
    {
        spin_on(active_processor_count());
    }
    if (role == "kernel")
    {
        const auto path = wil::GetModuleFileNameW<std::wstring>();
        for (;;)
        {
            GetFileAttributesW(path.c_str());
        }
    }
    for (;;)
    {
        Sleep(INFINITE);
    }
}

struct reference_reading
{
    std::int64_t creation_time;
    std::int64_t user_time;
    std::int64_t kernel_time;
    std::uint64_t working_set;
    std::uint64_t private_bytes;
};

auto ticks_in(const FILETIME& time) -> std::int64_t
{
    return static_cast<std::int64_t>(wil::filetime::to_int64(time));
}

auto read_reference(HANDLE process) -> reference_reading
{
    FILETIME creation{};
    FILETIME exit{};
    FILETIME kernel{};
    FILETIME user{};
    require(GetProcessTimes(process, &creation, &exit, &kernel, &user) != FALSE, "GetProcessTimes");
    PROCESS_MEMORY_COUNTERS_EX memory{};
    require(GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)) != FALSE,
            "GetProcessMemoryInfo");
    return {.creation_time = ticks_in(creation),
            .user_time = ticks_in(user),
            .kernel_time = ticks_in(kernel),
            .working_set = memory.WorkingSetSize,
            .private_bytes = memory.PrivateUsage};
}

struct observed_process
{
    const measured_process& row;
    process_change change;
    std::optional<double> cpu_usage;
};

// Finds the process in a successful observation.
auto find_process(const monitoring_observation& observation, std::uint32_t pid) -> std::optional<observed_process>
{
    const auto* measured = observation.result ? std::get_if<measured_snapshot>(&*observation.result) : nullptr;
    if (measured == nullptr)
    {
        return std::nullopt;
    }
    const auto row = std::ranges::find(measured->rows, pid, [](const auto& other) { return other.info.pid; });
    if (row == measured->rows.end())
    {
        return std::nullopt;
    }
    const auto index = static_cast<std::size_t>(row - measured->rows.begin());
    return observed_process{.row = *row,
                            .change = observation.changes.rows.at(index),
                            .cpu_usage = observation.changes.cpu_usage.at(index)};
}

struct usage_sample
{
    std::uint64_t number;
    std::int64_t busy;
    double uncapped;
    double elapsed_ms;
    bool is_above_limit;
};

// Recomputes CPU Usage without the limit, from the counters and completion times that the engine used,
// and compares the result with the capped or unavailable value that the engine delivered.
class usage_recorder
{
  public:
    void add(const monitoring_observation& observation, std::uint32_t pid, std::uint32_t processors)
    {
        const auto process = find_process(observation, pid);
        const auto before = std::exchange(previous, std::nullopt);
        const auto processors_before = std::exchange(previous_processors, processors);
        if (process && process->row.user_time.has_value() && process->row.kernel_time.has_value())
        {
            previous = {*process->row.user_time, *process->row.kernel_time};
        }
        const auto elapsed = observation.since_previous.value_or(0ns).count();
        const auto reported = process ? process->cpu_usage : std::nullopt;
        if (const auto reason = invalid_reason(process, before, elapsed, processors == processors_before);
            !reason.empty())
        {
            ++invalid[reason];
            disagreements += reported.has_value() ? 1 : 0;
            return;
        }
        const auto busy = previous->first - before->first + previous->second - before->second;
        const auto available = elapsed * processors;
        const auto uncapped = 100.0 * 100.0 * static_cast<double>(busy) / static_cast<double>(available);
        // Whole numbers keep rounding from moving a value across the limit.
        const bool is_above_limit = busy * 100 * 100 > available * 101;
        above_limit += is_above_limit ? 1 : 0;
        const bool agrees = is_above_limit
                                ? !reported.has_value()
                                : reported.has_value() && std::abs(*reported - std::min(uncapped, 100.0)) < 1e-9;
        disagreements += agrees ? 0 : 1;
        samples.push_back({.number = observation.number,
                           .busy = busy,
                           .uncapped = uncapped,
                           .elapsed_ms = static_cast<double>(elapsed) / 1e6,
                           .is_above_limit = is_above_limit});
    }

    std::vector<usage_sample> samples;
    std::map<std::string_view, int> invalid;
    std::size_t above_limit = 0;
    std::size_t disagreements = 0;

  private:
    using counters = std::pair<std::int64_t, std::int64_t>;

    [[nodiscard]] auto invalid_reason(const std::optional<observed_process>& process,
                                      const std::optional<counters>& before, std::int64_t elapsed,
                                      bool has_same_processors) const -> std::string_view
    {
        if (!process)
        {
            return "no measured row";
        }
        if (!previous)
        {
            return "counters unavailable";
        }
        if (!before)
        {
            return "no baseline";
        }
        if (process->change != process_change::none)
        {
            return "not continuing";
        }
        if (elapsed <= 0)
        {
            return "no elapsed time";
        }
        if (!has_same_processors || previous_processors == 0)
        {
            return "processor count changed";
        }
        return previous->first < before->first || previous->second < before->second ? "counter regression" : "";
    }

    std::optional<counters> previous;
    std::uint32_t previous_processors = 0;
};

// Checks the recorder against the engine on both sides of the limit, which a live run may never cross.
auto check_recorder() -> bool
{
    // One processor and one second per capture: 101%, the smallest step above it, then 50%.
    constexpr std::array<std::int64_t, 4> user_times{0, 10'100'000, 20'200'001, 25'200'001};
    std::size_t captures = 0;
    std::stop_source stop;
    monitoring_api api;
    api.capture = [&captures, &user_times]() -> collection_result {
        const auto user_time = user_times.at(captures);
        ++captures;
        return measured_snapshot{
            .rows = {{.info = {.pid = 4}, .creation_time = 1, .user_time = user_time, .kernel_time = 0}}};
    };
    std::chrono::steady_clock::time_point now;
    api.now = [&now] { return now; };
    api.processor_count = [] { return 1U; };
    api.wait = [&now](const auto&, auto start) { now = start; };
    usage_recorder recorder;
    run_monitoring({.interval = 1000ms,
                    .cancellation = stop.get_token(),
                    .consumer =
                        [&recorder, &stop, &user_times](const monitoring_observation& observation) {
                            recorder.add(observation, 4, 1);
                            if (observation.number == user_times.size())
                            {
                                stop.request_stop();
                            }
                        }},
                   api);
    return recorder.samples.size() == 3 && recorder.above_limit == 1 && recorder.disagreements == 0 &&
           recorder.invalid["no baseline"] == 1;
}

// Nearest rank, with the samples in ascending order.
auto percentile(std::span<const usage_sample> samples, double percent) -> double
{
    const auto rank = static_cast<std::size_t>(std::ceil(percent / 100 * static_cast<double>(samples.size())));
    return samples[std::max<std::size_t>(rank, 1) - 1].uncapped;
}

struct child_check
{
    child_process child;
    usage_recorder usage;
    reference_reading before{};
    reference_reading after{};
    std::optional<reference_reading> first;
    int captures = 0;
    int timing_mismatches = 0;
    int stable_pairs = 0;
    int memory_mismatches = 0;
};

// Compares one observation of a child with the reference readings around its capture.
void compare(child_check& check, const monitoring_observation& observation, std::string_view executable)
{
    const auto process = find_process(observation, check.child.pid);
    const auto& [role, handle, pid] = check.child;
    ++check.captures;
    if (!process || process->row.info.executable != executable || process->change != process_change::none)
    {
        ++check.timing_mismatches;
        std::println("DISCREPANCY observation {} {}: missing, renamed or not continuing", observation.number, role);
        return;
    }
    const auto& [before, after] = std::tie(check.before, check.after);
    const auto& row = process->row;
    const auto is_within = [](std::int64_t low, std::optional<std::int64_t> value, std::int64_t high) {
        return value.has_value() && low <= *value && *value <= high;
    };
    if (row.creation_time != before.creation_time || !is_within(before.user_time, row.user_time, after.user_time) ||
        !is_within(before.kernel_time, row.kernel_time, after.kernel_time))
    {
        ++check.timing_mismatches;
        std::println(
            "DISCREPANCY observation {} {}: creation {} not {}, user {} not in {}..{}, kernel {} not in {}..{}",
            observation.number, role, row.creation_time.value_or(-1), before.creation_time, row.user_time.value_or(-1),
            before.user_time, after.user_time, row.kernel_time.value_or(-1), before.kernel_time, after.kernel_time);
    }
    if (before.working_set == after.working_set && before.private_bytes == after.private_bytes)
    {
        ++check.stable_pairs;
        if (row.memory.working_set != before.working_set || row.memory.private_bytes != before.private_bytes)
        {
            ++check.memory_mismatches;
            std::println("DISCREPANCY observation {} {}: Working Set {} not {}, Private Bytes {} not {}",
                         observation.number, role, row.memory.working_set, before.working_set, row.memory.private_bytes,
                         before.private_bytes);
        }
    }
}

// Shows that each child did its kind of work, so that agreement on idle counters cannot pass for accuracy.
auto did_its_work(std::string_view role, std::chrono::duration<double> user, std::chrono::duration<double> kernel,
                  std::chrono::duration<double> elapsed) -> bool
{
    if (role == "sleeping")
    {
        return user + kernel < elapsed * 0.01;
    }
    if (role == "kernel")
    {
        return kernel > user && kernel > elapsed * 0.25;
    }
    // More than one processor's worth of time needs several threads.
    return user > elapsed * (role == "multi" ? 1.5 : 0.5);
}

// Prints the comparison for one child and returns whether it meets every requirement.
auto report(child_check& check, std::chrono::duration<double> elapsed) -> bool
{
    using ticks = std::chrono::duration<std::int64_t, std::ratio<1, 10'000'000>>;
    using seconds = std::chrono::duration<double>;
    const seconds user = ticks{check.after.user_time - check.first->user_time};
    const seconds kernel = ticks{check.after.kernel_time - check.first->kernel_time};
    std::ranges::sort(check.usage.samples, {}, &usage_sample::uncapped);
    std::println("{} | {} | {} | {} | {} | {:.3f} | {:.3f} | {} | {} | {:.3f} | {}", check.child.role, check.captures,
                 check.timing_mismatches, check.stable_pairs, check.memory_mismatches, user.count(), kernel.count(),
                 check.after.working_set, check.after.private_bytes,
                 check.usage.samples.empty() ? 0.0 : percentile(check.usage.samples, 50), check.usage.disagreements);
    const bool has_worked = did_its_work(check.child.role, user, kernel, elapsed);
    if (!has_worked)
    {
        std::println("FAILED: {} did not do its kind of work", check.child.role);
    }
    return has_worked && check.timing_mismatches == 0 && check.stable_pairs > 0 && check.memory_mismatches == 0 &&
           check.usage.disagreements == 0 && !check.usage.samples.empty();
}

// Starts and ends real processes between captures and checks that the next observation reports each change once.
class change_check
{
  public:
    change_check(HANDLE job_handle, std::string_view name) : job(job_handle), executable(name) {}

    void add(const monitoring_observation& observation)
    {
        constexpr auto cycle = 20;
        const auto phase = observation.number % cycle;
        // Before the first arrival there is no visitor to look for.
        if (visitor.pid != 0)
        {
            compare_changes(observation, phase);
        }
        if (phase == 5)
        {
            visitor = start_child(job, "sleeping");
            ++started;
        }
        if (phase == 10)
        {
            // Keeping the handle prevents Windows from reusing the PID.
            require(TerminateProcess(visitor.process.get(), 0) != FALSE, "TerminateProcess");
            require(WaitForSingleObject(visitor.process.get(), 10'000) == WAIT_OBJECT_0, "WaitForSingleObject");
        }
    }

    [[nodiscard]] auto report() const -> bool
    {
        std::println("{} processes started and ended: {} arrivals, {} departures, {} mismatches", started, arrivals,
                     departures, mismatches);
        return started > 0 && arrivals == started && departures == started && mismatches == 0;
    }

  private:
    void compare_changes(const monitoring_observation& observation, std::uint64_t phase)
    {
        const auto process = find_process(observation, visitor.pid);
        const bool is_arrival = process && process->change == process_change::arrival;
        const bool is_departure = std::ranges::any_of(observation.changes.departures, [this](const auto& departed) {
            return departed.pid == visitor.pid && departed.executable == executable;
        });
        arrivals += is_arrival ? 1 : 0;
        departures += is_departure ? 1 : 0;
        const bool is_same_process =
            !is_arrival || process->row.creation_time == read_reference(visitor.process.get()).creation_time;
        if (is_arrival != (phase == 6) || is_departure != (phase == 11) || !is_same_process)
        {
            ++mismatches;
            std::println("DISCREPANCY observation {}: arrival {}, departure {}", observation.number, is_arrival,
                         is_departure);
        }
    }

    HANDLE job;
    std::string_view executable;
    child_process visitor;
    int started = 0;
    int arrivals = 0;
    int departures = 0;
    int mismatches = 0;
};

auto check_accuracy() -> bool
{
    constexpr auto observations = 200;
    const auto executable = std::filesystem::path{wil::GetModuleFileNameW<std::wstring>()}.filename().string();
    const auto job = create_job();
    std::vector<child_check> checks;
    for (const std::string_view role : {"sleeping", "single", "multi", "kernel"})
    {
        checks.push_back({.child = start_child(job.get(), role)});
    }
    std::this_thread::sleep_for(1s);

    std::uint32_t processors = 0;
    monitoring_api api;
    api.capture = [&checks] {
        for (auto& check : checks)
        {
            check.before = read_reference(check.child.process.get());
        }
        auto result = collect_processes();
        for (auto& check : checks)
        {
            check.after = read_reference(check.child.process.get());
            check.first = check.first.value_or(check.after);
        }
        return result;
    };
    api.processor_count = [&processors] { return processors = active_processor_count(); };
    change_check changes{job.get(), executable};
    std::stop_source stop;
    std::chrono::steady_clock::duration elapsed{};
    run_monitoring(
        {.interval = 100ms,
         .cancellation = stop.get_token(),
         .consumer =
             [&checks, &processors, &changes, &stop, &elapsed, &executable](const monitoring_observation& observation) {
                 for (auto& check : checks)
                 {
                     compare(check, observation, executable);
                     check.usage.add(observation, check.child.pid, processors);
                 }
                 changes.add(observation);
                 elapsed += observation.since_previous.value_or(0ns);
                 if (observation.number == observations)
                 {
                     stop.request_stop();
                 }
             }},
        api);

    std::println("{} observations in {:.3f} s, {} logical processors", observations,
                 std::chrono::duration<double>{elapsed}.count(), processors);
    std::println("child | captures | timing mismatches | stable pairs | memory mismatches | user s | kernel s | "
                 "Working Set | Private Bytes | median CPU % | CPU disagreements");
    bool has_passed = true;
    for (auto& check : checks)
    {
        has_passed = report(check, elapsed) && has_passed;
    }
    return changes.report() && has_passed;
}

// Prints how often and for how long in a row the console shows N/A. The samples must be in observation order.
void report_unavailable(const usage_recorder& usage)
{
    std::map<std::uint64_t, int> runs;
    std::uint64_t length = 0;
    std::uint64_t previous = 0;
    for (const auto& sample : usage.samples | std::views::filter(&usage_sample::is_above_limit))
    {
        if (length != 0 && sample.number != previous + 1)
        {
            ++runs[length];
            length = 0;
        }
        ++length;
        previous = sample.number;
    }
    if (length != 0)
    {
        ++runs[length];
    }
    auto unavailable = usage.above_limit;
    auto observations = usage.samples.size();
    for (const auto count : usage.invalid | std::views::values)
    {
        unavailable += static_cast<std::size_t>(count);
        observations += static_cast<std::size_t>(count);
    }
    std::println("  N/A in {} of {} observations ({:.4f}%), runs above 101% as length: count {}", unavailable,
                 observations, 100.0 * static_cast<double>(unavailable) / static_cast<double>(observations), runs);
}

// Prints the uncapped distribution for one interval and returns whether it meets every requirement.
auto report(std::chrono::milliseconds interval, usage_recorder& usage) -> bool
{
    auto& samples = usage.samples;
    std::println("Interval {}: {} valid samples", interval, samples.size());
    for (const auto& [reason, count] : usage.invalid)
    {
        std::println("  invalid, {}: {}", reason, count);
    }
    if (samples.empty())
    {
        return false;
    }
    report_unavailable(usage);
    std::ranges::sort(samples, {}, &usage_sample::uncapped);
    const auto mean =
        std::ranges::fold_left(samples | std::views::transform(&usage_sample::uncapped), 0.0, std::plus{}) /
        static_cast<double>(samples.size());
    std::print("  uncapped %: mean {:.4f}, min {:.4f}", mean, samples.front().uncapped);
    for (const auto percent : {0.1, 1.0, 50.0, 95.0, 99.0, 99.9})
    {
        std::print(", p{} {:.4f}", percent, percentile(samples, percent));
    }
    std::println(", max {:.4f}", samples.back().uncapped);
    const auto capped = std::ranges::count_if(samples, [](const auto& sample) { return sample.uncapped > 100; });
    std::println(
        "  above 100%: {}, above 101%: {} ({:.4f}%), disagreements with the engine: {}", capped, usage.above_limit,
        100.0 * static_cast<double>(usage.above_limit) / static_cast<double>(samples.size()), usage.disagreements);
    for (const auto& sample : std::span{samples}.last(std::min<std::size_t>(samples.size(), 5)))
    {
        std::println("  high: {:.4f}% over {:.4f} ms at observation {}", sample.uncapped, sample.elapsed_ms,
                     sample.number);
    }
    // Windows adds processor time in whole clock ticks, so a short interval can contain one tick too many.
    DWORD adjustment = 0;
    DWORD tick = 0;
    BOOL is_adjustment_disabled = FALSE;
    require(GetSystemTimeAdjustment(&adjustment, &tick, &is_adjustment_disabled) != FALSE, "GetSystemTimeAdjustment");
    const auto tick_ms = static_cast<double>(tick) / 10'000;
    const auto partial = std::ranges::count_if(samples, [tick](const auto& sample) { return sample.busy % tick != 0; });
    const auto unexplained = std::ranges::count_if(samples, [tick_ms](const auto& sample) {
        return sample.uncapped / 100 * sample.elapsed_ms > sample.elapsed_ms + tick_ms;
    });
    std::println("  clock tick {} ms: {} samples are not whole ticks, {} exceed 100% by more than a tick per processor",
                 tick_ms, partial, unexplained);
    // Lower values mean that other work took the processors, so the run did not exercise the limit.
    const bool is_saturated = mean >= 95;
    if (!is_saturated)
    {
        std::println("  FAILED: the child did not saturate the processors");
    }
    return is_saturated && usage.disagreements == 0 && usage.above_limit * 1000 <= samples.size();
}

auto check_saturation(std::chrono::seconds duration) -> bool
{
    constexpr std::array intervals{100ms, 500ms, 1000ms};
    // An idle sleep would interrupt the run.
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    const auto job = create_job();
    const auto child = start_child(job.get(), "saturating");
    std::this_thread::sleep_for(1s);
    std::array<usage_recorder, intervals.size()> usage;
    {
        std::array<std::jthread, intervals.size()> engines;
        for (std::size_t i = 0; i < engines.size(); ++i)
        {
            engines.at(i) = std::jthread{
                [interval = intervals.at(i), pid = child.pid, &recorder = usage.at(i)](const std::stop_token& stop) {
                    std::uint32_t processors = 0;
                    monitoring_api api;
                    api.processor_count = [&processors] { return processors = active_processor_count(); };
                    run_monitoring({.interval = interval,
                                    .cancellation = stop,
                                    .consumer =
                                        [&recorder, &processors, pid](const monitoring_observation& observation) {
                                            recorder.add(observation, pid, processors);
                                        }},
                                   api);
                }};
        }
        std::this_thread::sleep_for(duration);
    }
    std::println("{} of saturation, {} logical processors, three engines at the same time", duration,
                 active_processor_count());
    bool has_passed = true;
    for (std::size_t i = 0; i < intervals.size(); ++i)
    {
        has_passed = report(intervals.at(i), usage.at(i)) && has_passed;
    }
    return has_passed;
}
} // namespace

int main(int argc, char** argv)
try
{
    const std::vector<std::string_view> arguments(argv + 1, argv + argc);
    if (arguments.size() == 2 && arguments[0] == "child")
    {
        run_child(arguments[1]);
    }
    int seconds = 0;
    const bool is_saturation = arguments.size() == 2 && arguments[0] == "saturate";
    if (is_saturation)
    {
        std::from_chars(arguments[1].data(), arguments[1].data() + arguments[1].size(), seconds);
    }
    if (is_saturation ? seconds <= 0 : !arguments.empty())
    {
        std::println(stderr, "Usage: accuracy [saturate <seconds>]");
        return EXIT_FAILURE;
    }
    if (wil::get_token_information<TOKEN_ELEVATION>().TokenIsElevated != 0)
    {
        std::println(stderr, "Run this check without elevation");
        return EXIT_FAILURE;
    }
    if (!check_recorder())
    {
        std::println(stderr, "The recorder does not match the engine at the limit");
        return EXIT_FAILURE;
    }
    const bool has_passed = is_saturation ? check_saturation(std::chrono::seconds{seconds}) : check_accuracy();
    std::println("{}", has_passed ? "PASSED" : "FAILED");
    return has_passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
catch (const std::system_error& error)
{
    std::println(stderr, "{}", error.what());
    return EXIT_FAILURE;
}
