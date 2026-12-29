#include "monitoring.h"
#include "capture_failure.h"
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
#include <vector>

void wait_for_start(const std::stop_token& cancellation, std::chrono::steady_clock::time_point start)
{
    std::binary_semaphore cancelled{0};
    const std::stop_callback wake{cancellation, [&cancelled] { cancelled.release(1); }};
    std::ignore = cancelled.try_acquire_until(start);
}

namespace
{
// What the next comparison needs to know about a process.
struct known_process
{
    process_info info;
    std::optional<std::int64_t> creation_time;
};
} // namespace

// Unavailable creation times come first among processes with the same PID.
static auto identity(const known_process& process) -> auto
{
    return std::tuple{process.info.pid, process.creation_time};
}

static auto known_processes(const collected_snapshot& snapshot) -> std::vector<known_process>
{
    std::vector<known_process> processes;
    if (const auto* measured = std::get_if<measured_snapshot>(&snapshot))
    {
        for (const auto& row : measured->rows)
        {
            processes.push_back({.info = row.info, .creation_time = row.creation_time});
        }
        return processes;
    }
    for (const auto& row : std::get<fallback_snapshot>(snapshot).rows())
    {
        processes.push_back({.info = row, .creation_time = std::nullopt});
    }
    return processes;
}

// Compares the process with a snapshot sorted by identity, which can repeat a PID that Windows reused while listing.
static auto change_since(const std::vector<known_process>& snapshot, const known_process& process) -> process_change
{
    const auto same_pid =
        std::ranges::equal_range(snapshot, process.info.pid, {}, [](const auto& other) { return other.info.pid; });
    if (same_pid.empty())
    {
        return process_change::arrival;
    }
    if (!process.creation_time)
    {
        return process_change::unknown_continuity;
    }
    if (std::ranges::binary_search(same_pid, process.creation_time, {}, &known_process::creation_time))
    {
        return process_change::none;
    }
    return same_pid.front().creation_time ? process_change::arrival : process_change::unknown_continuity;
}

// Compares the snapshot with the baseline, if there is one, and makes it the new baseline.
static auto update_baseline(std::optional<std::vector<known_process>>& baseline, const collected_snapshot& snapshot)
    -> process_changes
{
    auto current = known_processes(snapshot);
    process_changes changes;
    for (const auto& process : current)
    {
        changes.rows.push_back(baseline ? change_since(*baseline, process) : process_change::none);
    }
    std::ranges::sort(current, {}, &identity);
    if (baseline)
    {
        for (auto& process : *baseline)
        {
            // With the snapshots swapped, a departure looks like an arrival.
            if (change_since(current, process) == process_change::arrival)
            {
                changes.departures.push_back(std::move(process.info));
            }
        }
    }
    baseline = std::move(current);
    return changes;
}

// The native cause, with the Tool Help cause when that failed too.
using collection_problem = std::pair<capture_failure, std::optional<capture_failure>>;

static auto problem_in(const collection_result& result) -> std::optional<collection_problem>
{
    if (!result)
    {
        return collection_problem{result.error().native, result.error().fallback};
    }
    if (const auto* fallback = std::get_if<fallback_snapshot>(&*result))
    {
        return collection_problem{fallback->native(), std::nullopt};
    }
    return std::nullopt;
}

static auto notice_for(const std::optional<collection_problem>& previous,
                       const std::optional<collection_problem>& current) -> monitoring_notice
{
    if (current == previous)
    {
        return monitoring_notice::none;
    }
    return current ? monitoring_notice::warning : monitoring_notice::recovery;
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

void run_monitoring(std::chrono::milliseconds interval, const std::stop_token& cancellation,
                    std::move_only_function<void(monitoring_observation)> consumer, const monitoring_api& api)
{
    if (interval < minimum_monitoring_interval)
    {
        throw std::invalid_argument{"monitoring interval is below the minimum"};
    }
    // Half the clock's range, about 146 years, keeps the schedule from overflowing.
    constexpr auto longest =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::duration::max()) / 2;
    interval = std::min(interval, longest);
    auto start = api.now();
    auto asleep = api.time_asleep();
    std::optional<std::chrono::steady_clock::time_point> previous;
    std::optional<std::vector<known_process>> baseline;
    std::optional<collection_problem> last_problem;
    std::uint64_t number = 0;
    while (!cancellation.stop_requested())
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
        if (cancellation.stop_requested())
        {
            return;
        }
        // A sleep that interrupted the capture leaves unclear which side of it the data comes from.
        if (!result || api.time_asleep() != asleep)
        {
            baseline.reset();
        }
        process_changes changes;
        if (result)
        {
            changes = update_baseline(baseline, *result);
        }
        const auto problem = problem_in(result);
        const auto notice = notice_for(last_problem, problem);
        last_problem = problem;
        ++number;
        consumer({.number = number,
                  .completed_at = completed_at,
                  .since_previous = previous.transform([completed](auto time) { return completed - time; }),
                  .notice = notice,
                  .result = std::move(result),
                  .changes = std::move(changes)});
        previous = completed;
        start += interval;
        // Skip missed starts, but keep one that is due exactly now.
        if (const auto overrun = api.now() - start; overrun > std::chrono::steady_clock::duration::zero())
        {
            start += interval * (((overrun - std::chrono::steady_clock::duration{1}) / interval) + 1);
        }
        wait_for_start_or_resume(cancellation, start, asleep, api);
    }
}
