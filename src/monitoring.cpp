#include "monitoring.h"
#include "collection.h"
#include "snapshot.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <semaphore>
#include <stdexcept>
#include <stop_token>
#include <tuple>
#include <utility>
#include <variant>

void wait_for_start(const std::stop_token& cancellation, std::chrono::steady_clock::time_point start)
{
    std::binary_semaphore cancelled{0};
    const std::stop_callback wake{cancellation, [&cancelled] { cancelled.release(1); }};
    std::ignore = cancelled.try_acquire_until(start);
}

namespace
{
struct cpu_interval
{
    std::chrono::nanoseconds elapsed;
    std::uint32_t processors;
};
} // namespace

// Unavailable creation times come first among processes with the same PID.
static auto identity(const process_row& process) -> auto
{
    return std::tuple{process.info.pid, process.creation_time};
}

// The snapshot must be sorted by identity. It can repeat a PID that Windows reused while listing.
static auto change_since(const process_rows& snapshot, const process_row& process) -> process_change
{
    using enum process_change;
    const auto same_pid =
        std::ranges::equal_range(snapshot, process.info.pid, {}, [](const auto& other) { return other.info.pid; });
    if (same_pid.empty())
    {
        return arrival;
    }
    if (!process.creation_time.has_value())
    {
        return unknown_continuity;
    }
    if (std::ranges::binary_search(same_pid, process.creation_time, {}, &process_row::creation_time))
    {
        return none;
    }
    return same_pid.front().creation_time.has_value() ? arrival : unknown_continuity;
}

static auto ticks_since(std::optional<std::int64_t> before, std::optional<std::int64_t> now)
    -> std::optional<std::uint64_t>
{
    if (!before.has_value() || !now.has_value() || *now < *before)
    {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(*now - *before);
}

// Uses only integers, so that rounding cannot move a value across the limit.
static auto exceeds(std::uint64_t busy_ticks, const cpu_interval& interval, std::uint64_t limit_percent) -> bool
{
    constexpr std::uint64_t scale = 10'000;
    const auto elapsed = static_cast<std::uint64_t>(interval.elapsed.count());
    const auto rate = limit_percent * interval.processors;
    const auto whole = elapsed / scale;
    if (whole > UINT64_MAX / rate)
    {
        return false;
    }
    const auto limit = whole * rate;
    return busy_ticks > limit && busy_ticks - limit > elapsed % scale * rate / scale;
}

// Windows counts processor time in whole clock steps, so an interval can include one step more on each processor than
// its length accounts for. That matters most in short intervals. In long ones, 1% covers other timing differences.
static auto exceeds_limit(std::uint64_t busy_ticks, const cpu_interval& interval) -> bool
{
    constexpr std::chrono::microseconds clock_step{15'625};
    constexpr std::uint64_t whole = 100;
    constexpr std::uint64_t whole_with_margin = 101;
    return exceeds(busy_ticks, interval, whole_with_margin) &&
           exceeds(busy_ticks, {.elapsed = interval.elapsed + clock_step, .processors = interval.processors}, whole);
}

static auto cpu_usage_since(const process_rows& snapshot, const process_row& process, const cpu_interval& interval)
    -> std::optional<double>
{
    const auto before = std::ranges::lower_bound(snapshot, identity(process), {}, &identity);
    const auto user = ticks_since(before->user_time, process.user_time);
    const auto kernel = ticks_since(before->kernel_time, process.kernel_time);
    // Counters are never negative, so the sum of two differences fits.
    if (!user.has_value() || !kernel.has_value() || exceeds_limit(*user + *kernel, interval))
    {
        return std::nullopt;
    }
    constexpr auto full = 100.0;
    constexpr auto nanoseconds_per_tick = 100;
    return std::min(full, static_cast<double>(*user + *kernel) * nanoseconds_per_tick * full /
                              (static_cast<double>(interval.elapsed.count()) * interval.processors));
}

static auto update_baseline(std::optional<process_rows>& baseline, collected_snapshot snapshot,
                            const std::optional<cpu_interval>& interval) -> observed_snapshot
{
    using enum process_change;
    auto current = snapshot.rows;
    std::ranges::sort(current, {}, &identity);
    observed_snapshot observed{.processes = {}, .departures = {}, .cause = snapshot.cause};
    observed.processes.reserve(snapshot.rows.size());
    for (auto& process : snapshot.rows)
    {
        const auto change = baseline ? change_since(*baseline, process) : none;
        // PID 0 is the idle time, not a process that uses the processor.
        const bool can_measure = baseline && interval && change == none && process.info.pid != 0;
        const auto cpu_usage = can_measure ? cpu_usage_since(*baseline, process, *interval) : std::nullopt;
        observed.processes.push_back({.row = std::move(process), .change = change, .cpu_usage = cpu_usage});
    }
    if (baseline)
    {
        for (auto& process : *baseline)
        {
            // With the snapshots swapped, a departure looks like an arrival.
            if (change_since(current, process) == arrival)
            {
                observed.departures.push_back(std::move(process.info));
            }
        }
    }
    baseline = std::move(current);
    return observed;
}

static auto problem_in(const collection_result& result) -> std::optional<monitoring_problem>
{
    if (!result)
    {
        return result.error();
    }
    return result->cause;
}

static auto notice_for(const std::optional<monitoring_problem>& previous,
                       const std::optional<monitoring_problem>& current) -> monitoring_notice
{
    if (current == previous)
    {
        return std::monostate{};
    }
    if (current)
    {
        return *current;
    }
    return monitoring_recovery{};
}

// Windows does not count sleep towards the timeout of a wait, so a long wait has to stop regularly to notice a resume.
static void wait_for_start_or_resume(const std::stop_token& cancellation, std::chrono::steady_clock::time_point start,
                                     std::chrono::steady_clock::duration asleep, const monitoring_api& api)
{
    constexpr std::chrono::seconds resume_check_interval{1};
    while (!cancellation.stop_requested() && api.time_asleep() == asleep)
    {
        const auto now = api.now();
        if (now >= start)
        {
            return;
        }
        api.wait(cancellation, std::min(start, now + resume_check_interval));
    }
}

void run_monitoring(const monitoring_session& session, const monitoring_api& api)
{
    if (session.interval < minimum_monitoring_interval)
    {
        throw std::invalid_argument{"monitoring interval is below the minimum"};
    }
    // Half the clock's range, about 146 years, keeps the schedule from overflowing.
    constexpr auto longest =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::duration::max()) / 2;
    const auto interval = std::min(session.interval, longest);
    auto start = api.now();
    auto asleep = api.time_asleep();
    std::optional<std::chrono::steady_clock::time_point> previous;
    std::optional<std::uint32_t> previous_processors;
    std::optional<process_rows> baseline;
    std::optional<monitoring_problem> last_problem;
    std::uint64_t number = 0;
    while (!session.cancellation.stop_requested())
    {
        // This also catches a sleep during the previous capture or delivery, whose data must not remain the baseline.
        if (const auto current = api.time_asleep(); current != asleep)
        {
            asleep = current;
            baseline.reset();
            start = api.now();
        }
        auto result = api.capture();
        const auto completed = api.now();
        const auto completed_at = api.wall_clock();
        const auto processors = api.processor_count();
        const auto elapsed = previous.transform([completed](auto time) { return completed - time; });
        if (session.cancellation.stop_requested())
        {
            return;
        }
        // A sleep that interrupted the capture leaves unclear which side of it the data comes from.
        if (!result || api.time_asleep() != asleep)
        {
            baseline.reset();
        }
        const auto problem = problem_in(result);
        const bool is_comparable = elapsed > std::chrono::steady_clock::duration::zero() && processors > 0U &&
                                   processors == previous_processors;
        const auto comparison =
            is_comparable ? std::optional{cpu_interval{.elapsed = *elapsed, .processors = *processors}} : std::nullopt;
        auto outcome = std::move(result).transform([&baseline, &comparison](collected_snapshot snapshot) {
            return update_baseline(baseline, std::move(snapshot), comparison);
        });
        const auto notice = notice_for(last_problem, problem);
        last_problem = problem;
        ++number;
        session.consumer({.number = number,
                          .completed_at = completed_at,
                          .since_previous = elapsed,
                          .notice = notice,
                          .outcome = std::move(outcome)});
        previous = completed;
        previous_processors = processors;
        start += interval;
        // A start that is due exactly now is not missed.
        if (const auto overrun = api.now() - start; overrun > std::chrono::steady_clock::duration::zero())
        {
            start += interval * (((overrun - std::chrono::steady_clock::duration{1}) / interval) + 1);
        }
        wait_for_start_or_resume(session.cancellation, start, asleep, api);
    }
}
