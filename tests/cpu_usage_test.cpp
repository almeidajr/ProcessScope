#include "capture_failure.h"
#include "collection.h"
#include "monitoring.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

static constexpr std::uint32_t ordinary_pid = 8;
// With one processor and one second between captures, this many ticks are 1% of the machine.
static constexpr std::int64_t percent = 100'000;

namespace
{
struct sample
{
    std::optional<std::int64_t> user = 0;
    std::optional<std::int64_t> kernel = 0;
    std::optional<std::int64_t> creation_time = 1;
    std::chrono::nanoseconds capture{};
    std::uint32_t processors = 1;
    process_change change = process_change::none;
    std::optional<double> usage = std::nullopt;
};
} // namespace

static auto process(std::uint32_t pid, const sample& values) -> measured_process
{
    return {.info = {.pid = pid, .executable = "a"},
            .creation_time = values.creation_time,
            .user_time = values.user,
            .kernel_time = values.kernel};
}

static auto native(const sample& values) -> attempt
{
    measured_snapshot snapshot;
    snapshot.rows.push_back(process(ordinary_pid, values));
    // The delivery keeps the last attempt from ending when the next start is due. The script only stops during a wait.
    return {.result = std::move(snapshot), .capture = values.capture, .delivery = 1ns, .processors = values.processors};
}

static void expect_usage(std::span<const sample> samples)
{
    std::vector<attempt> script;
    for (const auto& values : samples)
    {
        script.push_back(native(values));
    }
    const auto session = run_script(script, 1s);
    ASSERT_EQ(session.observations.size(), samples.size());
    for (const auto& [observation, expected] : std::views::zip(session.observations, samples))
    {
        EXPECT_EQ(observation.changes.rows.at(0), expected.change) << "observation " << observation.number;
        const auto usage = observation.changes.cpu_usage.at(0);
        EXPECT_EQ(usage.has_value(), expected.usage.has_value()) << "observation " << observation.number;
        EXPECT_DOUBLE_EQ(usage.value_or(0), expected.usage.value_or(0)) << "observation " << observation.number;
    }
}

TEST(cpu_usage, adds_user_and_kernel_time_since_the_previous_observation)
{
    static constexpr std::array samples{sample{.user = 7, .kernel = 9},
                                        sample{.user = 2'000'007, .kernel = 500'009, .usage = 25.0},
                                        sample{.user = 2'000'007, .kernel = 500'009, .usage = 0.0},
                                        sample{.user = 2'000'008, .kernel = 500'009, .usage = 0.00001}};
    expect_usage(samples);
}

TEST(cpu_usage, divides_by_the_real_elapsed_time_and_every_processor)
{
    // The second capture completes after 2.5 seconds, and the third starts at 3 seconds.
    static constexpr std::array samples{
        sample{.processors = 4}, sample{.user = 100 * percent, .capture = 1500ms, .processors = 4, .usage = 10.0},
        sample{.user = 200 * percent, .processors = 4, .usage = 50.0}};
    expect_usage(samples);
}

TEST(cpu_usage, needs_valid_counters_in_consecutive_observations)
{
    static constexpr std::array samples{sample{},
                                        sample{.user = std::nullopt, .kernel = 2 * percent},
                                        sample{.user = 3 * percent, .kernel = 3 * percent},
                                        sample{.user = 4 * percent, .kernel = 4 * percent, .usage = 2.0},
                                        sample{.user = 5 * percent, .kernel = std::nullopt},
                                        sample{.user = 6 * percent, .kernel = 6 * percent},
                                        sample{.user = 8 * percent, .kernel = 8 * percent, .usage = 4.0}};
    expect_usage(samples);
}

TEST(cpu_usage, restarts_after_either_counter_regresses_without_breaking_continuity)
{
    static constexpr std::array samples{sample{.user = 5 * percent, .kernel = 5 * percent},
                                        sample{.user = 4 * percent, .kernel = 50 * percent},
                                        sample{.user = 5 * percent, .kernel = 50 * percent, .usage = 1.0},
                                        sample{.user = 50 * percent, .kernel = 49 * percent},
                                        sample{.user = 50 * percent, .kernel = 51 * percent, .usage = 2.0}};
    expect_usage(samples);
}

TEST(cpu_usage, restarts_after_the_processor_count_changes_or_is_unknown)
{
    static constexpr std::array samples{sample{.user = 0, .processors = 1},
                                        sample{.user = 4 * percent, .processors = 2},
                                        sample{.user = 8 * percent, .processors = 2, .usage = 2.0},
                                        sample{.user = 12 * percent, .processors = 0},
                                        sample{.user = 16 * percent, .processors = 0},
                                        sample{.user = 20 * percent, .processors = 2},
                                        sample{.user = 24 * percent, .processors = 2, .usage = 2.0}};
    expect_usage(samples);
}

TEST(cpu_usage, restarts_when_no_time_elapsed)
{
    // Negative capture times stop the clock and then turn it back a second, which a steady clock should never do.
    static constexpr std::array samples{sample{}, sample{.usage = 0.0}, sample{.user = percent, .capture = -1s},
                                        sample{.user = 2 * percent, .capture = -3s},
                                        sample{.user = 9 * percent, .capture = 3s, .usage = 1.0}};
    expect_usage(samples);
}

TEST(cpu_usage, resumes_on_the_second_capture_after_a_missing_creation_time)
{
    using enum process_change;
    static constexpr std::array samples{
        sample{}, sample{.user = percent, .creation_time = std::nullopt, .change = unknown_continuity},
        sample{.user = 2 * percent, .change = unknown_continuity}, sample{.user = 3 * percent, .usage = 1.0}};
    expect_usage(samples);
}

TEST(cpu_usage, is_unavailable_for_arrivals_and_pid_0_but_not_pid_4)
{
    const auto idle = [](const sample& values) { return process(0, values); };
    const auto system = [](const sample& values) { return process(4, values); };
    measured_snapshot before;
    before.rows.push_back(system({}));
    before.rows.push_back(idle({}));
    before.rows.push_back(process(ordinary_pid, {}));
    measured_snapshot after;
    after.rows.push_back(process(ordinary_pid, {.user = percent, .creation_time = 2}));
    after.rows.push_back(process(1, {.user = percent}));
    after.rows.push_back(idle({.user = percent}));
    after.rows.push_back(system({.user = percent}));
    const std::array script{attempt{.result = before}, attempt{.result = after}};
    const auto session = run_script(script, 1s);
    constexpr std::array<std::optional<double>, 4> expected{std::nullopt, std::nullopt, std::nullopt, 1.0};
    EXPECT_TRUE(std::ranges::equal(session.observations.back().changes.cpu_usage, expected, {}, std::identity{},
                                   std::identity{}));
}

TEST(cpu_usage, never_spans_a_fallback_or_failed_attempt)
{
    constexpr native_failure denied{.operation = native_operation::query, .status = -1};
    constexpr windows_failure no_snapshot{.operation = windows_operation::create_snapshot, .error = 5};
    listed_processes listed;
    listed.push_back({.pid = ordinary_pid, .executable = "a"});
    const attempt fallback{.result = fallback_snapshot{listed, denied}};
    const attempt failed{.result = std::unexpected(collection_failure{.native = denied, .fallback = no_snapshot})};
    const auto used = [](std::int64_t user) { return native({.user = user}); };
    const std::array script{used(0), fallback,          used(percent),    used(2 * percent),
                            failed,  used(3 * percent), used(4 * percent)};
    const auto session = run_script(script, 1s);
    std::vector<std::optional<double>> usage;
    for (const auto& observation : session.observations)
    {
        usage.append_range(observation.changes.cpu_usage);
    }
    constexpr std::array<std::optional<double>, 6> expected{std::nullopt, std::nullopt, std::nullopt,
                                                            1.0,          std::nullopt, 1.0};
    EXPECT_TRUE(std::ranges::equal(usage, expected, {}, std::identity{}, std::identity{}));
}

// One second plus one clock step of 15.625 ms.
static constexpr std::int64_t limit = 10'156'250;

TEST(cpu_usage, caps_values_up_to_exactly_one_clock_step_more_than_elapsed)
{
    static constexpr std::array samples{sample{}, sample{.user = 99 * percent, .usage = 99.0},
                                        sample{.user = 200 * percent, .usage = 100.0},
                                        sample{.user = 200 * percent, .kernel = limit, .usage = 100.0}};
    expect_usage(samples);
}

TEST(cpu_usage, restarts_after_the_smallest_input_above_the_limit)
{
    static constexpr std::array one_tick_more{sample{}, sample{.user = limit, .kernel = 1},
                                              sample{.user = limit + percent, .kernel = 1, .usage = 1.0}};
    expect_usage(one_tick_more);
    static constexpr std::array one_nanosecond_less{sample{.capture = 1ns}, sample{.user = limit},
                                                    sample{.user = limit + percent, .usage = 1.0}};
    expect_usage(one_nanosecond_less);
}

TEST(cpu_usage, allows_one_clock_step_on_every_processor_in_a_short_interval)
{
    // The captures complete 100 ms apart, so four processors have 4 * 115.625 ms.
    static constexpr std::int64_t short_limit = 4'625'000;
    static constexpr std::array at_limit{sample{.capture = 900ms, .processors = 4},
                                         sample{.user = short_limit, .processors = 4, .usage = 100.0}};
    expect_usage(at_limit);
    static constexpr std::array one_tick_more{sample{.capture = 900ms, .processors = 4},
                                              sample{.user = short_limit + 1, .processors = 4}};
    expect_usage(one_tick_more);
}

TEST(cpu_usage, allows_101_percent_when_that_is_more_than_a_clock_step)
{
    // The second capture completes 10 seconds after the first.
    static constexpr std::int64_t long_limit = 101'000'000;
    static constexpr std::array at_limit{sample{}, sample{.user = long_limit, .capture = 9s, .usage = 100.0}};
    expect_usage(at_limit);
    static constexpr std::array one_tick_more{sample{}, sample{.user = long_limit + 1, .capture = 9s}};
    expect_usage(one_tick_more);
}

static constexpr std::chrono::nanoseconds century_capture = std::chrono::hours{876'000} - 1s;

TEST(cpu_usage, decides_the_limit_exactly_for_large_inputs)
{
    // Fills 64 processors to 101% for the whole time.
    static constexpr std::int64_t century_limit = 2'038'487'040'000'000'000;
    static constexpr std::array at_limit{
        sample{.processors = 64},
        sample{.user = century_limit - 1, .kernel = 1, .capture = century_capture, .processors = 64, .usage = 100.0}};
    expect_usage(at_limit);
    static constexpr std::array one_tick_more{
        sample{.processors = 64},
        sample{.user = century_limit, .kernel = 1, .capture = century_capture, .processors = 64}};
    expect_usage(one_tick_more);
}

TEST(cpu_usage, handles_the_largest_counters_and_processor_count)
{
    static constexpr std::array one_processor{sample{}, sample{.user = INT64_MAX, .kernel = INT64_MAX}};
    expect_usage(one_processor);
    static constexpr std::array largest{sample{.processors = UINT32_MAX}, sample{.user = INT64_MAX,
                                                                                 .kernel = INT64_MAX,
                                                                                 .capture = century_capture,
                                                                                 .processors = UINT32_MAX,
                                                                                 .usage = 1.3619251956494164e-05}};
    expect_usage(largest);
}
