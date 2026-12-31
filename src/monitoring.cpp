#include "monitoring.h"
#include "clock.h"
#include "collection.h"
#include "snapshot.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <tuple>
#include <utility>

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

// The snapshot must be sorted by identity. Null when it is not certain that both are the same process.
static auto find_process(const process_rows& snapshot, const process_row& process) -> const process_row*
{
    if (!process.creation_time.has_value())
    {
        return nullptr;
    }
    const auto match = std::ranges::lower_bound(snapshot, identity(process), {}, &identity);
    return match != snapshot.end() && identity(*match) == identity(process) ? std::to_address(match) : nullptr;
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

static auto cpu_usage_since(const process_row& before, const process_row& process, const cpu_interval& interval)
    -> std::optional<double>
{
    const auto user = ticks_since(before.user_time, process.user_time);
    const auto kernel = ticks_since(before.kernel_time, process.kernel_time);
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

namespace
{
struct compared_capture
{
    std::optional<std::chrono::steady_clock::duration> since_previous;
    std::expected<observed_snapshot, collection_failure> outcome;
};

class snapshot_comparison
{
  public:
    // Keeps the preceding completion time, because the next observation still reports the time since then.
    void discard_baseline()
    {
        baseline.reset();
    }

    auto compare_and_advance(collection_result result, std::chrono::steady_clock::time_point completed,
                             std::optional<std::uint32_t> processors) -> compared_capture
    {
        const auto elapsed = previous_completed.transform([completed](auto time) { return completed - time; });
        const bool is_comparable = elapsed > std::chrono::steady_clock::duration::zero() && processors > 0U &&
                                   processors == previous_processors;
        const auto interval =
            is_comparable ? std::optional{cpu_interval{.elapsed = *elapsed, .processors = *processors}} : std::nullopt;
        previous_completed = completed;
        previous_processors = processors;
        if (!result)
        {
            discard_baseline();
        }
        return {.since_previous = elapsed,
                .outcome = std::move(result).transform([this, &interval](collected_snapshot snapshot) {
                    return update_baseline(std::move(snapshot), interval);
                })};
    }

  private:
    auto update_baseline(collected_snapshot snapshot, const std::optional<cpu_interval>& interval) -> observed_snapshot
    {
        auto current = snapshot.rows;
        std::ranges::sort(current, {}, &identity);
        observed_snapshot observed{.processes = {}, .cause = snapshot.cause};
        observed.processes.reserve(snapshot.rows.size());
        for (auto& process : snapshot.rows)
        {
            const auto* const before = baseline ? find_process(*baseline, process) : nullptr;
            // PID 0 is the idle time, not a process that uses the processor.
            const bool can_measure = before != nullptr && interval && process.info.pid != 0;
            const auto cpu_usage = can_measure ? cpu_usage_since(*before, process, *interval) : std::nullopt;
            observed.processes.push_back({.row = std::move(process), .cpu_usage = cpu_usage});
        }
        baseline = std::move(current);
        return observed;
    }

    std::optional<process_rows> baseline;
    std::optional<std::chrono::steady_clock::time_point> previous_completed;
    std::optional<std::uint32_t> previous_processors;
};
} // namespace

// Windows does not count sleep towards the timeout of a wait, so a long wait has to stop regularly to notice a resume.
static void wait_for_start_or_resume(const std::stop_token& cancellation, std::chrono::steady_clock::time_point start,
                                     std::chrono::steady_clock::duration asleep, const monitoring_clock& clock)
{
    constexpr std::chrono::seconds resume_check_interval{1};
    while (!cancellation.stop_requested() && clock.time_asleep() == asleep)
    {
        const auto now = clock.now();
        if (now >= start)
        {
            return;
        }
        clock.wait(cancellation, std::min(start, now + resume_check_interval));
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
    auto start = api.clock.now();
    auto asleep = api.clock.time_asleep();
    snapshot_comparison comparison;
    std::uint64_t number = 0;
    while (!session.cancellation.stop_requested())
    {
        // This also catches a sleep during the previous capture or delivery, whose data must not remain the baseline.
        if (const auto current = api.clock.time_asleep(); current != asleep)
        {
            asleep = current;
            comparison.discard_baseline();
            start = api.clock.now();
        }
        auto result = api.capture();
        const auto completed = api.clock.now();
        const auto completed_at = api.clock.wall_time();
        const auto processors = api.processor_count();
        if (session.cancellation.stop_requested())
        {
            return;
        }
        // A sleep that interrupted the capture leaves unclear which side of it the data comes from.
        if (api.clock.time_asleep() != asleep)
        {
            comparison.discard_baseline();
        }
        auto [since_previous, outcome] = comparison.compare_and_advance(std::move(result), completed, processors);
        ++number;
        session.consumer({.number = number,
                          .completed_at = completed_at,
                          .since_previous = since_previous,
                          .outcome = std::move(outcome)});
        start += interval;
        // A start that is due exactly now is not missed.
        if (const auto overrun = api.clock.now() - start; overrun > std::chrono::steady_clock::duration::zero())
        {
            start += interval * (((overrun - std::chrono::steady_clock::duration{1}) / interval) + 1);
        }
        wait_for_start_or_resume(session.cancellation, start, asleep, api.clock);
    }
}
