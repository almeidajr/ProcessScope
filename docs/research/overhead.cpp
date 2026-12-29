// Measures the cost, latency and long-run behavior of monitoring. See overhead.md.
#include "collection.h"
#include "command.h"
#include "monitoring.h"
#include "sleep_time.h"
#include "snapshot.h"
#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <functional>
#include <future>
#include <iterator>
#include <limits>
#include <mutex>
#include <numeric>
#include <optional>
#include <print>
#include <psapi.h>
#include <ratio>
#include <realtimeapiset.h>
#include <semaphore>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tlhelp32.h>
#include <type_traits>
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
using steady = std::chrono::steady_clock;
using seconds = std::chrono::duration<double>;
using milliseconds = std::chrono::duration<double, std::milli>;

constexpr std::array monitoring_intervals{100ms, 500ms, 1000ms};

void require(bool is_satisfied, const char* operation)
{
    if (!is_satisfied)
    {
        throw std::system_error{static_cast<int>(GetLastError()), std::system_category(), operation};
    }
}

// Prints the outcome of one requirement and returns it.
auto check(bool is_satisfied, std::string_view requirement) -> bool
{
    std::println("  {}: {}", is_satisfied ? "ok" : "FAILED", requirement);
    return is_satisfied;
}

// Counts native captures and the range of processes in them. Any other outcome would distort a measurement.
struct population
{
    std::size_t captures = 0;
    std::size_t unsuccessful = 0;
    std::size_t fewest = std::numeric_limits<std::size_t>::max();
    std::size_t most = 0;

    void add(const collection_result& result)
    {
        const auto* measured = result ? std::get_if<measured_snapshot>(&*result) : nullptr;
        if (measured == nullptr)
        {
            ++unsuccessful;
            return;
        }
        ++captures;
        fewest = std::min(fewest, measured->rows.size());
        most = std::max(most, measured->rows.size());
    }

    [[nodiscard]] auto report() const -> bool
    {
        std::println("  {} native captures of {}..{} processes", captures, fewest, most);
        return check(captures > 0 && unsuccessful == 0, "every capture was native");
    }
};

// Nearest rank.
auto percentile(std::vector<milliseconds> times, double percent) -> milliseconds
{
    if (times.empty())
    {
        return milliseconds::max();
    }
    std::ranges::sort(times);
    const auto rank = static_cast<std::size_t>(std::ceil(percent / 100 * static_cast<double>(times.size())));
    return times[std::max<std::size_t>(rank, 1) - 1];
}

void print_times(std::string_view name, const std::vector<milliseconds>& times)
{
    std::println("  {}: {} samples, median {:.4f} ms, p95 {:.4f} ms, max {:.4f} ms", name, times.size(),
                 percentile(times, 50).count(), percentile(times, 95).count(), percentile(times, 100).count());
}

// The slope of a line through equally spaced values, in units per value, and the standard error of that slope.
struct line_fit
{
    double slope;
    double error;
};

// Least squares, for at least three values.
auto fit_line(std::span<const double> values) -> line_fit
{
    const auto count = static_cast<double>(values.size());
    const auto mean = std::reduce(values.begin(), values.end()) / count;
    double covariance = 0;
    double offset_squares = 0;
    double value_squares = 0;
    double offset = (1 - count) / 2;
    for (const auto value : values)
    {
        covariance += offset * (value - mean);
        offset_squares += offset * offset;
        value_squares += (value - mean) * (value - mean);
        ++offset;
    }
    const auto slope = covariance / offset_squares;
    const auto unexplained = std::max(0.0, value_squares - slope * covariance);
    return {.slope = slope, .error = std::sqrt(unexplained / (count - 2) / offset_squares)};
}

auto check_statistics() -> bool
{
    std::vector<milliseconds> times;
    for (int i = 200; i > 0; --i)
    {
        times.emplace_back(i);
    }
    const auto rising = fit_line(std::array{3.0, 5.0, 7.0, 9.0});
    // The squares around the mean sum to 3, of which the slope explains 0.2.
    const auto noisy = fit_line(std::array{0.0, 0.0, 2.0, 0.0});
    return percentile(times, 95) == 190ms && rising.slope == 2 && rising.error == 0 && noisy.slope == 0.2 &&
           std::abs(noisy.error - std::sqrt(2.8 / 2 / 5)) < 1e-12;
}

// Engine and console overhead

struct processor_counters
{
    std::uint64_t cycles;
    std::int64_t ticks;
};

auto read_counters(HANDLE process) -> processor_counters
{
    ULONG64 cycles = 0;
    require(QueryProcessCycleTime(process, &cycles) != FALSE, "QueryProcessCycleTime");
    FILETIME creation{};
    FILETIME exit{};
    FILETIME kernel{};
    FILETIME user{};
    require(GetProcessTimes(process, &creation, &exit, &kernel, &user) != FALSE, "GetProcessTimes");
    return {.cycles = cycles,
            .ticks = static_cast<std::int64_t>(wil::filetime::to_int64(kernel) + wil::filetime::to_int64(user))};
}

// How fast the cycle count of a running thread advances. Other work can only lower a reading, so the highest is best.
auto measure_cycle_rate() -> double
{
    double highest = 0;
    for (int i = 0; i < 25; ++i)
    {
        ULONG64 before = 0;
        ULONG64 after = 0;
        require(QueryThreadCycleTime(GetCurrentThread(), &before) != FALSE, "QueryThreadCycleTime");
        const auto start = steady::now();
        auto now = start;
        while (now - start < 20ms)
        {
            now = steady::now();
        }
        require(QueryThreadCycleTime(GetCurrentThread(), &after) != FALSE, "QueryThreadCycleTime");
        highest = std::max(highest, static_cast<double>(after - before) / seconds{now - start}.count());
    }
    return highest;
}

// Percentages of the whole machine.
struct processor_share
{
    double by_cycles;
    double by_times;
};

// Measures the processes over the same period.
auto measure_shares(std::span<const HANDLE> processes, seconds duration, double cycle_rate)
    -> std::vector<processor_share>
{
    std::vector<processor_counters> before;
    for (auto* const process : processes)
    {
        before.push_back(read_counters(process));
    }
    const auto start = steady::now();
    std::this_thread::sleep_for(duration);
    const auto available = seconds{steady::now() - start}.count() * active_processor_count();
    std::vector<processor_share> shares;
    for (std::size_t i = 0; i < processes.size(); ++i)
    {
        const auto after = read_counters(processes[i]);
        shares.push_back(
            {.by_cycles = 100 * static_cast<double>(after.cycles - before[i].cycles) / cycle_rate / available,
             .by_times = 100 * static_cast<double>(after.ticks - before[i].ticks) / 1e7 / available});
    }
    return shares;
}

void print_share(std::string_view name, processor_share share)
{
    std::println("  {}: {:.4f}% by cycles, {:.4f}% by process times", name, share.by_cycles, share.by_times);
}

struct console_command
{
    // Closing the job ends the command, however the probe ends.
    wil::unique_handle job;
    wil::unique_handle process;
    DWORD pid = 0;
};

// Starts the shipping command in a console of its own with a hidden window.
auto start_command(std::chrono::milliseconds interval) -> console_command
{
    console_command command{.job = wil::unique_handle{CreateJobObjectW(nullptr, nullptr)}};
    require(!!command.job, "CreateJobObject");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    require(SetInformationJobObject(command.job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)) !=
                FALSE,
            "SetInformationJobObject");
    const auto path = std::filesystem::path{wil::GetModuleFileNameW<std::wstring>()}.parent_path() /
                      "build/x64-release/ProcessScope.exe";
    auto line = L"ProcessScope --monitor --interval " + std::to_wstring(interval.count());
    STARTUPINFOW startup{.cb = sizeof(startup), .dwFlags = STARTF_USESHOWWINDOW, .wShowWindow = SW_HIDE};
    wil::unique_process_information info;
    require(CreateProcessW(path.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NEW_CONSOLE,
                           nullptr, nullptr, &startup, &info) != FALSE,
            "CreateProcess for out/build/x64-release/ProcessScope.exe");
    if (AssignProcessToJobObject(command.job.get(), info.hProcess) == FALSE)
    {
        const auto error = GetLastError();
        TerminateProcess(info.hProcess, 1);
        SetLastError(error);
        require(false, "AssignProcessToJobObject");
    }
    require(ResumeThread(info.hThread) != static_cast<DWORD>(-1), "ResumeThread");
    command.process.reset(std::exchange(info.hProcess, nullptr));
    command.pid = info.dwProcessId;
    return command;
}

// Windows starts one console host as the only child of the command.
auto open_console_host(DWORD parent) -> wil::unique_handle
{
    const wil::unique_tool_help_snapshot snapshot{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
    require(!!snapshot, "CreateToolhelp32Snapshot");
    PROCESSENTRY32W entry{.dwSize = sizeof(entry)};
    for (auto has_entry = Process32FirstW(snapshot.get(), &entry); has_entry != FALSE;
         has_entry = Process32NextW(snapshot.get(), &entry))
    {
        if (entry.th32ParentProcessID == parent)
        {
            wil::unique_handle host{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID)};
            require(!!host, "OpenProcess for the console host");
            return host;
        }
    }
    SetLastError(ERROR_NOT_FOUND);
    require(false, "Console host");
    return {};
}

auto check_overhead(std::chrono::seconds duration) -> bool
{
    constexpr std::array limits{1.0, 0.5, 0.25};
    constexpr auto settling_time = 2s;
    const auto cycle_rate = measure_cycle_rate();
    std::println("Cycle count of a running thread: {:.1f} MHz", cycle_rate / 1e6);
    bool has_passed = true;
    for (std::size_t i = 0; i < monitoring_intervals.size(); ++i)
    {
        const auto interval = monitoring_intervals.at(i);
        std::println("Interval {}, {} per measurement", interval, duration);
        population processes;
        processor_share engine_share{};
        {
            const std::jthread engine{[interval, &processes](const std::stop_token& stop) {
                run_monitoring(
                    {.interval = interval,
                     .cancellation = stop,
                     .consumer = [&processes](
                                     const monitoring_observation& observation) { processes.add(observation.result); }},
                    {});
            }};
            std::this_thread::sleep_for(settling_time);
            // The rest of the probe sleeps during the measurement, so the process is the engine.
            engine_share = measure_shares(std::array{GetCurrentProcess()}, duration, cycle_rate).front();
        }
        const auto command = start_command(interval);
        std::this_thread::sleep_for(settling_time);
        const auto host = open_console_host(command.pid);
        const auto console_shares = measure_shares(std::array{command.process.get(), host.get()}, duration, cycle_rate);
        require(WaitForSingleObject(command.process.get(), 0) == WAIT_TIMEOUT, "The command stopped early");

        print_share("engine", engine_share);
        print_share("ProcessScope.exe, engine included", console_shares[0]);
        print_share("console host", console_shares[1]);
        std::println("  console overhead: {:.4f}% by cycles",
                     console_shares[0].by_cycles - engine_share.by_cycles + console_shares[1].by_cycles);
        has_passed = processes.report() && has_passed;
        has_passed = check(std::max(engine_share.by_cycles, engine_share.by_times) <= limits.at(i),
                           std::format("engine uses at most {}% of the machine by either measure", limits.at(i))) &&
                     has_passed;
    }
    return has_passed;
}

// Display

// What happened since the last display. It cannot allocate, so its size does not depend on the length of a stall.
struct interruption_summary
{
    std::uint64_t observations = 0;
    std::uint64_t failed = 0;
    std::uint64_t degraded = 0;
    std::uint64_t warnings = 0;
    std::uint64_t recoveries = 0;
    std::optional<capture_failure> last_cause;

    void add(const monitoring_observation& observation)
    {
        ++observations;
        warnings += observation.notice == monitoring_notice::warning ? 1 : 0;
        recoveries += observation.notice == monitoring_notice::recovery ? 1 : 0;
        if (!observation.result)
        {
            ++failed;
            last_cause = observation.result.error().native;
        }
        else if (const auto* fallback = std::get_if<fallback_snapshot>(&*observation.result))
        {
            ++degraded;
            last_cause = fallback->native();
        }
    }
};
static_assert(std::is_trivially_copyable_v<interruption_summary>);

struct display_update
{
    monitoring_observation observation;
    interruption_summary since_last_display;
    steady::time_point delivered_at;
};

// Hands observations to a display thread the way a GUI would: only the newest one waits.
class pending_observation
{
  public:
    void hand_off(monitoring_observation observation)
    {
        const auto delivered_at = steady::now();
        // Destroyed after the lock is released.
        std::optional<display_update> replaced;
        {
            const std::scoped_lock lock{guard};
            summary.add(observation);
            replaced = std::exchange(pending, display_update{.observation = std::move(observation),
                                                             .since_last_display = summary,
                                                             .delivered_at = delivered_at});
        }
        changed.notify_one();
    }

    // Waits for an observation. Returns nothing after close().
    auto take() -> std::optional<display_update>
    {
        std::unique_lock lock{guard};
        changed.wait(lock, [this] { return pending.has_value() || is_closed; });
        summary = {};
        return std::exchange(pending, std::nullopt);
    }

    // Discards the pending observation and returns whether there was one.
    auto close() -> bool
    {
        std::optional<display_update> discarded;
        {
            const std::scoped_lock lock{guard};
            is_closed = true;
            discarded = std::exchange(pending, std::nullopt);
        }
        changed.notify_one();
        return discarded.has_value();
    }

  private:
    std::mutex guard;
    std::condition_variable changed;
    std::optional<display_update> pending;
    interruption_summary summary;
    bool is_closed = false;
};

// Capture and handoff latency

auto check_latency(std::chrono::seconds duration) -> bool
{
    bool has_passed = true;
    for (const auto interval : monitoring_intervals)
    {
        std::vector<milliseconds> captures;
        std::vector<milliseconds> handoffs;
        std::vector<milliseconds> callbacks;
        population processes;
        pending_observation display;
        {
            const std::jthread screen{[&display, &handoffs] {
                while (const auto update = display.take())
                {
                    handoffs.emplace_back(steady::now() - update->delivered_at);
                }
            }};
            {
                const std::jthread engine{
                    [interval, &captures, &callbacks, &processes, &display](const std::stop_token& stop) {
                        monitoring_api api;
                        api.capture = [&captures] {
                            const auto start = steady::now();
                            auto result = collect_processes();
                            captures.emplace_back(steady::now() - start);
                            return result;
                        };
                        run_monitoring({.interval = interval,
                                        .cancellation = stop,
                                        .consumer =
                                            [&callbacks, &processes, &display](monitoring_observation observation) {
                                                processes.add(observation.result);
                                                const auto start = steady::now();
                                                display.hand_off(std::move(observation));
                                                callbacks.emplace_back(steady::now() - start);
                                            }},
                                       api);
                    }};
                std::this_thread::sleep_for(duration);
            }
            display.close();
        }
        std::println("Interval {}, {}", interval, duration);
        print_times("capture", captures);
        print_times("handoff to the display thread", handoffs);
        print_times("engine blocked by the handoff", callbacks);
        has_passed = processes.report() && has_passed;
        has_passed = check(percentile(captures, 95) <= 25ms, "p95 capture is at most 25 ms") && has_passed;
        has_passed = check(percentile(handoffs, 95) <= 5ms, "p95 handoff is at most 5 ms") && has_passed;
    }
    return has_passed;
}

// Stop latency

enum class stop_point : std::uint8_t
{
    idle,
    capture,
    delivery
};

struct stopped_session
{
    milliseconds latency;
    int captures;
    int deliveries;
};

// Runs one session and stops it during the wait after the first observation, or during the second capture or delivery.
auto stop_session(stop_point point, std::chrono::milliseconds interval, milliseconds delay) -> stopped_session
{
    std::binary_semaphore reached{0};
    std::binary_semaphore stop_requested{0};
    int captures = 0;
    int deliveries = 0;
    std::jthread engine{
        [point, interval, &reached, &stop_requested, &captures, &deliveries](const std::stop_token& stop) {
            monitoring_api api;
            api.capture = [point, &reached, &stop_requested, &captures] {
                if (++captures == 2 && point == stop_point::capture)
                {
                    reached.release();
                    stop_requested.acquire();
                }
                return collect_processes();
            };
            run_monitoring({.interval = interval,
                            .cancellation = stop,
                            .consumer =
                                [point, &reached, &stop_requested, &deliveries](const monitoring_observation&) {
                                    ++deliveries;
                                    if (deliveries == 1 && point == stop_point::idle)
                                    {
                                        reached.release();
                                    }
                                    if (deliveries == 2 && point == stop_point::delivery)
                                    {
                                        reached.release();
                                        stop_requested.acquire();
                                    }
                                }},
                           api);
        }};
    reached.acquire();
    std::this_thread::sleep_for(delay);
    const auto start = steady::now();
    engine.request_stop();
    stop_requested.release();
    engine.join();
    return {.latency = steady::now() - start, .captures = captures, .deliveries = deliveries};
}

auto check_stops(int repetitions) -> bool
{
    struct scenario
    {
        std::string_view name;
        stop_point point;
        std::chrono::milliseconds interval;
        int captures;
        int deliveries;
    };
    constexpr std::array scenarios{
        scenario{.name = "idle", .point = stop_point::idle, .interval = 1s, .captures = 1, .deliveries = 1},
        scenario{.name = "idle", .point = stop_point::idle, .interval = 60s, .captures = 1, .deliveries = 1},
        scenario{.name = "capture", .point = stop_point::capture, .interval = 100ms, .captures = 2, .deliveries = 1},
        scenario{.name = "delivery", .point = stop_point::delivery, .interval = 100ms, .captures = 2, .deliveries = 2}};
    bool has_passed = true;
    for (const auto& [name, point, interval, captures, deliveries] : scenarios)
    {
        std::vector<milliseconds> latencies;
        int unexpected = 0;
        for (int i = 0; i < repetitions; ++i)
        {
            // Spread idle stops over most of a second, after the delivery and before the next start.
            const auto delay = point == stop_point::idle ? 20ms + milliseconds{900.0 * i / repetitions} : 0ms;
            const auto session = stop_session(point, interval, delay);
            latencies.push_back(session.latency);
            unexpected += session.captures != captures || session.deliveries != deliveries ? 1 : 0;
        }
        std::println("Stop during {}, interval {}", name, interval);
        print_times("stop", latencies);
        has_passed = check(unexpected == 0, "no capture started and no callback ran after the stop") && has_passed;
        if (point == stop_point::idle)
        {
            has_passed = check(percentile(latencies, 95) < 100ms, "p95 is below 100 ms") && has_passed;
        }
    }
    return has_passed;
}

// Sustained run

struct memory_sample
{
    std::uint64_t private_bytes;
    DWORD handles;
    std::size_t processes;
};

auto read_memory(std::size_t processes) -> memory_sample
{
    PROCESS_MEMORY_COUNTERS_EX memory{};
    require(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),
                                 sizeof(memory)) != FALSE,
            "GetProcessMemoryInfo");
    DWORD handles = 0;
    require(GetProcessHandleCount(GetCurrentProcess(), &handles) != FALSE, "GetProcessHandleCount");
    return {.private_bytes = memory.PrivateUsage, .handles = handles, .processes = processes};
}

struct memory_part
{
    double private_bytes;
    double handles;
};

// Prints the medians and ranges of consecutive samples and returns the medians.
auto summarize(std::span<const memory_sample> samples) -> memory_part
{
    const auto values = [samples](auto member) {
        std::vector<double> sorted;
        for (const auto& sample : samples)
        {
            sorted.push_back(static_cast<double>(sample.*member));
        }
        std::ranges::sort(sorted);
        return sorted;
    };
    const auto bytes = values(&memory_sample::private_bytes);
    const auto handles = values(&memory_sample::handles);
    const auto processes = values(&memory_sample::processes);
    const memory_part medians{.private_bytes = bytes[bytes.size() / 2], .handles = handles[handles.size() / 2]};
    std::println("{} | {:.0f} | {:.0f}..{:.0f} | {:.0f} | {:.0f}..{:.0f} | {:.0f}..{:.0f}", samples.size(),
                 medians.private_bytes, bytes.front(), bytes.back(), medians.handles, handles.front(), handles.back(),
                 processes.front(), processes.back());
    return medians;
}

// Fits a line through one sample per second and returns whether nothing accumulates.
auto report_memory(std::span<const memory_sample> samples, const memory_part& first, const memory_part& last) -> bool
{
    std::vector<double> bytes;
    std::vector<double> handles;
    for (const auto& sample : samples)
    {
        bytes.push_back(static_cast<double>(sample.private_bytes));
        handles.push_back(sample.handles);
    }
    constexpr auto kibibyte = 1024.0;
    constexpr auto seconds_per_hour = 3600;
    constexpr auto captures_per_second = 10;
    const auto bytes_line = fit_line(bytes);
    const auto bytes_per_capture = bytes_line.slope / captures_per_second;
    const auto error_per_capture = bytes_line.error / captures_per_second;
    std::println("  Private Bytes: first {:.0f}, last {:.0f}, slope {:.1f} KiB/h or {:.2f} bytes per capture, "
                 "standard error {:.2f}",
                 bytes.front(), bytes.back(), bytes_line.slope * seconds_per_hour / kibibyte, bytes_per_capture,
                 error_per_capture);
    std::println("  handles: first {}, last {}, slope {:.3f} per hour", handles.front(), handles.back(),
                 fit_line(handles).slope * seconds_per_hour);
    const auto growth = std::max(last.private_bytes - first.private_bytes, bytes.back() - bytes.front());
    bool has_passed = check(growth <= 5 * kibibyte * kibibyte,
                            std::format("Private Bytes grew by at most 5 MiB ({:.1f} KiB)", growth / kibibyte));
    // The heap hands out at least 16 bytes, so a leak in every capture has at least this slope. In a short run, freed
    // memory that the heap keeps for a while can look like one, so the slope must also stand out from the noise.
    has_passed = check(bytes_per_capture < 16 || bytes_per_capture < 3 * error_per_capture,
                       "no upward trend in Private Bytes") &&
                 has_passed;
    return check(last.handles <= first.handles, "no accumulating handles") && has_passed;
}

// Runs the shipping command without its output, so that the engine, the formatting and Ctrl+C handling all count.
auto check_sustained(std::chrono::seconds warmup, std::chrono::seconds duration) -> bool
{
    constexpr std::size_t parts = 10;
    const auto expected = static_cast<std::size_t>(duration.count());
    const auto part_size = expected / parts;
    // Allocated in full before the warmup, so that the probe itself does not grow.
    std::vector<memory_sample> samples(expected);
    std::size_t taken = 0;
    std::vector<memory_part> summaries;
    summaries.reserve(parts);
    population processes;
    std::size_t process_count = 0;
    std::stop_source stop;
    auto next = steady::now() + warmup;

    std::println("Warmup {}, then {} at 100 ms", warmup, duration);
    std::println("samples | median Private Bytes | range | median handles | range | processes");
    monitoring_api api;
    // Before a capture, the engine holds only its baseline.
    api.capture = [&samples, &taken, &summaries, &processes, &process_count, &stop, &next, part_size] {
        if (steady::now() >= next && taken < samples.size())
        {
            samples[taken] = read_memory(process_count);
            ++taken;
            next += 1s;
            if (taken % part_size == 0 && summaries.size() < parts)
            {
                summaries.push_back(summarize(std::span{samples}.first(taken).last(part_size)));
            }
            if (taken == samples.size())
            {
                stop.request_stop();
            }
        }
        auto result = collect_processes();
        processes.add(result);
        const auto* measured = result ? std::get_if<measured_snapshot>(&*result) : nullptr;
        process_count = measured != nullptr ? measured->rows.size() : 0;
        return result;
    };
    constexpr std::array arguments{"--monitor", "--interval", "100"};
    const auto status =
        run_command(arguments, stop, {.print = [](std::string_view) { /* Only the output is left out. */ }}, api);
    if (!check(status == EXIT_SUCCESS && taken == samples.size() && summaries.size() == parts, "the run completed"))
    {
        return false;
    }
    const bool is_native = processes.report();
    return report_memory(samples, summaries.front(), summaries.back()) && is_native;
}

// Stalled display

// An extra process whose processor time grows by a different step in every capture. Its CPU Usage therefore shows
// which two captures the engine compared.
constexpr std::uint32_t marker_pid = 0xFFFFFFFE;

auto marker_step(std::uint64_t capture) -> std::int64_t
{
    constexpr auto ticks_per_step = 1000;
    constexpr auto steps = 100;
    return static_cast<std::int64_t>((capture % steps) + 1) * ticks_per_step;
}

auto is_compared_with_preceding_capture(const monitoring_observation& observation) -> bool
{
    const auto* measured = observation.result ? std::get_if<measured_snapshot>(&*observation.result) : nullptr;
    if (measured == nullptr || !observation.since_previous)
    {
        return false;
    }
    const auto marker = std::ranges::find(measured->rows, marker_pid, [](const auto& row) { return row.info.pid; });
    if (marker == measured->rows.end())
    {
        return false;
    }
    const auto usage = observation.changes.cpu_usage.at(static_cast<std::size_t>(marker - measured->rows.begin()));
    const auto available = seconds{*observation.since_previous}.count() * active_processor_count();
    const auto expected = 100 * static_cast<double>(marker_step(observation.number)) / 1e7 / available;
    return usage.has_value() && std::abs(*usage - expected) < 1e-9;
}

// Captures real processes and the marker. During a stall it can also replace captures with failures and fallbacks.
class interrupted_capture
{
  public:
    interrupted_capture(std::chrono::seconds stall_length, bool should_fail)
        : stall(stall_length), is_interrupting(should_fail)
    {
    }

    // Called by the display thread.
    void begin_stall()
    {
        stalled_at = steady::now();
    }

    auto operator()() -> collection_result
    {
        ++captures;
        busy += marker_step(captures);
        auto result = collect_processes();
        auto* measured = result ? std::get_if<measured_snapshot>(&*result) : nullptr;
        if (measured == nullptr)
        {
            return result;
        }
        constexpr native_failure cause{.operation = native_operation::query, .status = -1};
        const auto elapsed = steady::now() - stalled_at.load();
        if (is_interrupting && elapsed >= stall / 3 && elapsed < stall / 2)
        {
            ++failed;
            return std::unexpected{collection_failure{
                .native = cause,
                .fallback = windows_failure{.operation = windows_operation::create_snapshot, .error = 1}}};
        }
        if (is_interrupting && elapsed >= stall / 2 && elapsed < stall * 2 / 3)
        {
            ++degraded;
            listed_processes rows;
            for (auto& row : measured->rows)
            {
                rows.push_back(std::move(row.info));
            }
            return fallback_snapshot{std::move(rows), cause};
        }
        measured->rows.push_back({.info = {.pid = marker_pid, .executable = "marker"},
                                  .creation_time = 1,
                                  .user_time = busy,
                                  .kernel_time = 0});
        return result;
    }

    std::atomic<std::uint64_t> failed = 0;
    std::atomic<std::uint64_t> degraded = 0;

  private:
    // Finer than seconds, so that fractions of a short stall are exact.
    steady::duration stall;
    bool is_interrupting;
    // Before the first stall, the elapsed time is negative.
    std::atomic<steady::time_point> stalled_at{steady::now() + 24h};
    std::uint64_t captures = 0;
    std::int64_t busy = 0;
};

auto check_stalls(std::string_view name, bool is_interrupting, std::chrono::seconds stall, int stalls) -> bool
{
    interrupted_capture capture{stall, is_interrupting};
    pending_observation display;
    std::atomic<std::uint64_t> newest = 0;
    std::jthread engine{[&capture, &display, &newest](const std::stop_token& stop) {
        monitoring_api api;
        api.capture = std::ref(capture);
        run_monitoring({.interval = 100ms,
                        .cancellation = stop,
                        .consumer =
                            [&display, &newest](monitoring_observation observation) {
                                const auto number = observation.number;
                                display.hand_off(std::move(observation));
                                newest = number;
                            }},
                       api);
    }};
    bool has_passed = true;
    auto displayed = display.take().value().observation.number;
    std::uint64_t failed = 0;
    std::uint64_t degraded = 0;
    for (int i = 0; i < stalls; ++i)
    {
        capture.begin_stall();
        std::this_thread::sleep_for(stall);
        const auto newest_before = newest.load();
        const auto [observation, summary, delivered_at] = display.take().value();
        const auto age = milliseconds{steady::now() - delivered_at};
        const auto gap = observation.number - displayed;
        const auto expected_failed = capture.failed - std::exchange(failed, capture.failed.load());
        const auto expected_degraded = capture.degraded - std::exchange(degraded, capture.degraded.load());
        const bool is_newest = observation.number >= newest_before;
        const bool is_consecutive = is_compared_with_preceding_capture(observation);
        const bool has_right_summary =
            summary.observations == gap && summary.failed == expected_failed && summary.degraded == expected_degraded &&
            summary.warnings == (is_interrupting ? 2 : 0) && summary.recoveries == (is_interrupting ? 1 : 0) &&
            summary.last_cause.has_value() == is_interrupting &&
            (!is_interrupting || (expected_failed > 0 && expected_degraded > 0));
        const bool is_right = is_newest && is_consecutive && has_right_summary && gap > 1;
        has_passed = is_right && has_passed;
        std::println("{} | {} | {} | {} | {:.1f} | {:.1f} | {} | {} | {} | {} | {}", name, displayed,
                     observation.number, gap - 1, age.count(),
                     milliseconds{observation.since_previous.value_or(0ns)}.count(), summary.failed, summary.degraded,
                     summary.warnings, summary.recoveries, is_right ? "ok" : "FAILED");
        displayed = observation.number;
    }
    engine.request_stop();
    engine.join();
    display.close();
    return has_passed;
}

// Stops monitoring halfway through a stall, then waits for the display to wake up and find nothing.
auto check_stopped_stalls(std::chrono::seconds stall, int stalls) -> bool
{
    int stopped = 0;
    int with_pending = 0;
    int late = 0;
    for (; stopped < stalls; ++stopped)
    {
        pending_observation display;
        int refreshes = 0;
        std::jthread engine{[&display](const std::stop_token& stop) {
            run_monitoring(
                {.interval = 100ms,
                 .cancellation = stop,
                 .consumer =
                     [&display](monitoring_observation observation) { display.hand_off(std::move(observation)); }},
                {});
        }};
        std::jthread screen{[&display, &refreshes, stall] {
            while (display.take())
            {
                ++refreshes;
                std::this_thread::sleep_for(stall);
            }
        }};
        std::this_thread::sleep_for(stall / 2.0);
        engine.request_stop();
        engine.join();
        with_pending += display.close() ? 1 : 0;
        screen.join();
        late += refreshes != 1 ? 1 : 0;
    }
    std::println("stopped with pending data {} of {} times, late refreshes {}", with_pending, stopped, late);
    return with_pending == stalls && late == 0;
}

auto check_stalled_displays(std::chrono::seconds stall, int stalls) -> bool
{
    std::println("{} stalls of {} per scenario at 100 ms, three independent engines", stalls, stall);
    std::println("scenario | displayed before | displayed after | skipped | age ms | since previous ms | failed | "
                 "degraded | warnings | recoveries | result");
    auto healthy = std::async(std::launch::async, &check_stalls, "healthy", false, stall, stalls);
    auto interrupted = std::async(std::launch::async, &check_stalls, "interrupted", true, stall, stalls);
    auto stopped = std::async(std::launch::async, &check_stopped_stalls, stall, stalls);
    bool has_passed = check(healthy.get(), "the display shows the newest observation, a gap and a consecutive pair");
    has_passed = check(interrupted.get(), "the display also summarizes each failure and recovery") && has_passed;
    return check(stopped.get(), "stopping discards pending data") && has_passed;
}

// Sleep and resume

using asleep_clock = std::function<steady::duration()>;

// Time awake stands still during sleep, so its value when sleep began is also its value at the resume.
auto time_awake() -> steady::duration
{
    ULONGLONG ticks = 0;
    QueryUnbiasedInterruptTime(&ticks);
    return std::chrono::duration_cast<steady::duration>(
        std::chrono::duration<std::int64_t, std::ratio<1, 10'000'000>>{static_cast<std::int64_t>(ticks)});
}

struct logged_observation
{
    std::uint64_t number;
    steady::duration awake;
    steady::duration asleep;
    std::optional<steady::duration> since_previous;
    bool is_successful;
    std::size_t processes;
    std::size_t with_cpu_usage;
    std::size_t changes;
};

auto log_entry(const monitoring_observation& observation, steady::duration asleep) -> logged_observation
{
    const auto* measured = observation.result ? std::get_if<measured_snapshot>(&*observation.result) : nullptr;
    const auto& changes = observation.changes;
    const auto changed_rows =
        std::ranges::count_if(changes.rows, [](auto change) { return change != process_change::none; });
    const auto measured_rows =
        std::ranges::count_if(changes.cpu_usage, [](const auto& usage) { return usage.has_value(); });
    return {.number = observation.number,
            .awake = time_awake(),
            .asleep = asleep,
            .since_previous = observation.since_previous,
            .is_successful = measured != nullptr,
            .processes = changes.rows.size(),
            .with_cpu_usage = static_cast<std::size_t>(measured_rows),
            .changes = static_cast<std::size_t>(changed_rows) + changes.departures.size()};
}

struct resume
{
    steady::duration awake;
    steady::duration asleep_before;
};

// Prints the observations around the resume and returns whether the first one after it is a prompt fresh baseline.
auto report_resume(std::chrono::milliseconds interval, std::span<const logged_observation> log, const resume& resumed)
    -> bool
{
    std::println("Interval {}", interval);
    std::println("  number | ms awake since the resume | since previous ms | successful | processes | with CPU Usage | "
                 "changes");
    const auto first =
        std::ranges::find_if(log, [&resumed](const auto& entry) { return entry.asleep > resumed.asleep_before; });
    const auto shown_before = std::min<std::ptrdiff_t>(first - log.begin(), 3);
    for (const auto& entry : std::ranges::subrange{first - shown_before, log.end()})
    {
        std::println("  {} | {:.0f} | {:.0f} | {} | {} | {} | {}", entry.number,
                     milliseconds{entry.awake - resumed.awake}.count(),
                     milliseconds{entry.since_previous.value_or(0ns)}.count(), entry.is_successful, entry.processes,
                     entry.with_cpu_usage, entry.changes);
    }
    if (!check(first != log.begin() && first != log.end(), "there are observations before and after the resume"))
    {
        return false;
    }
    bool has_passed = check(first->is_successful && first->with_cpu_usage == 0 && first->changes == 0,
                            "the first observation after the resume is a fresh baseline");
    // The engine looks for a resume every second.
    has_passed = check(first->awake - resumed.awake <= 2s, "it came within 2 s of the resume") && has_passed;
    if (interval > 1s)
    {
        return has_passed;
    }
    const auto second = std::next(first);
    return check(second != log.end() && second->with_cpu_usage > 0 && second->since_previous <= interval * 3 / 2,
                 "the next observation is on schedule and has CPU Usage") &&
           has_passed;
}

// Waits for the computer to sleep and resume while two engines monitor it. The probe's own clock tells it when that
// happens. The trial replaces that clock, the engine's clock or both.
auto watch_sleep(std::chrono::seconds patience, const asleep_clock& probe_clock, const asleep_clock& engine_clock)
    -> bool
{
    constexpr std::array<std::chrono::milliseconds, 2> intervals{1s, 60s};
    std::array<std::vector<logged_observation>, intervals.size()> logs;
    std::optional<resume> resumed;
    {
        std::array<std::jthread, intervals.size()> engines;
        for (std::size_t i = 0; i < engines.size(); ++i)
        {
            engines.at(i) = std::jthread{[interval = intervals.at(i), &log = logs.at(i), &probe_clock,
                                          &engine_clock](const std::stop_token& stop) {
                monitoring_api api;
                api.time_asleep = engine_clock;
                run_monitoring({.interval = interval,
                                .cancellation = stop,
                                .consumer =
                                    [&log, &probe_clock](const monitoring_observation& observation) {
                                        log.push_back(log_entry(observation, probe_clock()));
                                    }},
                               api);
            }};
        }
        const auto start = time_awake();
        resume last{.awake = start, .asleep_before = probe_clock()};
        while (!resumed && time_awake() - start < patience)
        {
            std::this_thread::sleep_for(10ms);
            const auto asleep = probe_clock();
            if (asleep != last.asleep_before)
            {
                std::println("Slept for {:.1f} s. Collecting a few more observations.",
                             seconds{asleep - last.asleep_before}.count());
                resumed = last;
                std::this_thread::sleep_for(6s);
            }
            last = {.awake = time_awake(), .asleep_before = asleep};
        }
    }
    if (!check(resumed.has_value(), "the computer slept and resumed"))
    {
        return false;
    }
    bool has_passed = true;
    for (std::size_t i = 0; i < intervals.size(); ++i)
    {
        has_passed = report_resume(intervals.at(i), logs.at(i), *resumed) && has_passed;
    }
    return has_passed;
}

auto check_sleep(std::chrono::seconds patience) -> bool
{
    std::println("This check needs you to put the computer to sleep and wake it once.\n"
                 "  1. Save your work in other programs.\n"
                 "  2. Wait 10 seconds, then choose Start > Power > Sleep within {}.\n"
                 "  3. Leave the computer asleep for at least 30 seconds.\n"
                 "  4. Wake it with the keyboard or the power button and sign in.\n"
                 "  5. Return to this window. The last line says PASSED or FAILED.\n"
                 "Waiting for the computer to sleep.",
                 patience);
    return watch_sleep(patience, &time_asleep, &time_asleep);
}

// Simulates a sleep to show that the check accepts a fresh baseline and rejects an engine that missed the resume.
auto try_sleep_check() -> bool
{
    const auto simulated_sleep = [] {
        return [resumed_at = steady::now() + 3s] { return time_asleep() + (steady::now() < resumed_at ? 0s : 60s); };
    };
    std::println("Simulated sleep of 60 s that the engine notices");
    const auto noticed = simulated_sleep();
    const bool is_accepted = watch_sleep(10s, noticed, noticed);
    std::println("Simulated sleep of 60 s that the engine misses, which has to fail");
    const bool is_rejected = !watch_sleep(10s, simulated_sleep(), &time_asleep);
    std::println("Trial result");
    const bool has_passed = check(is_accepted, "a fresh baseline is accepted");
    return check(is_rejected, "a missed resume is rejected") && has_passed;
}

// Returns nothing unless every argument is a positive whole number.
auto parse_numbers(std::span<const std::string_view> arguments) -> std::optional<std::vector<int>>
{
    std::vector<int> numbers;
    for (const auto argument : arguments)
    {
        int number = 0;
        const auto [end, error] = std::from_chars(argument.data(), argument.data() + argument.size(), number);
        if (error != std::errc{} || end != argument.data() + argument.size() || number <= 0)
        {
            return std::nullopt;
        }
        numbers.push_back(number);
    }
    return numbers;
}

// Returns nothing for unknown arguments.
auto run_check(std::span<const std::string_view> arguments) -> std::optional<bool>
{
    const auto numbers = arguments.empty() ? std::nullopt : parse_numbers(arguments.subspan(1));
    if (!numbers)
    {
        return std::nullopt;
    }
    const auto mode = arguments.front();
    const auto length = [&numbers](std::size_t index) { return std::chrono::seconds{numbers->at(index)}; };
    if (mode == "sleep" && numbers->size() == 1)
    {
        return check_sleep(length(0));
    }
    // An idle sleep would interrupt every other measurement.
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    if (mode == "overhead" && numbers->size() == 1)
    {
        return check_overhead(length(0));
    }
    if (mode == "latency" && numbers->size() == 1)
    {
        return check_latency(length(0));
    }
    if (mode == "stop" && numbers->size() == 1)
    {
        return check_stops(numbers->front());
    }
    if (mode == "sustained" && numbers->size() == 2 && length(1) >= 10s)
    {
        return check_sustained(length(0), length(1));
    }
    if (mode == "stall" && numbers->size() == 2)
    {
        return check_stalled_displays(length(0), numbers->back());
    }
    if (mode == "sleep-trial" && numbers->empty())
    {
        return try_sleep_check();
    }
    return std::nullopt;
}
} // namespace

int main(int argc, char** argv)
try
{
    if (wil::get_token_information<TOKEN_ELEVATION>().TokenIsElevated != 0)
    {
        std::println(stderr, "Run this check without elevation");
        return EXIT_FAILURE;
    }
    if (!check_statistics())
    {
        std::println(stderr, "The statistics are wrong");
        return EXIT_FAILURE;
    }
    // Instructions and partial results have to reach a log at once.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const std::vector<std::string_view> arguments(argv + 1, argv + argc);
    const auto has_passed = run_check(arguments);
    if (!has_passed.has_value())
    {
        std::println(stderr, "Usage: overhead overhead <seconds per measurement>\n"
                             "       overhead latency <seconds per interval>\n"
                             "       overhead stop <repetitions>\n"
                             "       overhead sustained <warmup seconds> <seconds, at least 10>\n"
                             "       overhead stall <seconds per stall, at least 3> <stalls>\n"
                             "       overhead sleep <seconds to wait>\n"
                             "       overhead sleep-trial");
        return EXIT_FAILURE;
    }
    population processes;
    processes.add(collect_processes());
    std::println("{} logical processors, {} processes at the end", active_processor_count(), processes.most);
    std::println("{}", *has_passed ? "PASSED" : "FAILED");
    return *has_passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
catch (const std::system_error& error)
{
    std::println(stderr, "{}", error.what());
    return EXIT_FAILURE;
}
