#include "collection.h"
#include "monitoring.h"
#include "scripted_monitoring.h"
#include "sleep_time.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

using namespace std::chrono_literals;

static constexpr auto second = 1000ms;

// Lists one process. A different PID makes any comparison with another snapshot report a departure.
static auto process(std::uint32_t pid) -> collection_result
{
    measured_snapshot snapshot;
    snapshot.rows.push_back({.info = {.pid = pid, .executable = "process"}, .creation_time = 1});
    return snapshot;
}

// Counts the departures in each observation, and checks the numbering and the arrivals.
static auto departures(const scripted_session& session) -> std::vector<std::size_t>
{
    std::vector<std::size_t> counts;
    for (const auto& observation : session.observations)
    {
        const auto count = observation.changes.departures.size();
        counts.push_back(count);
        EXPECT_EQ(observation.number, counts.size());
        EXPECT_EQ(observation.changes.rows.at(0), count == 0 ? process_change::none : process_change::arrival);
    }
    return counts;
}

static auto counts(std::initializer_list<std::size_t> values) -> std::vector<std::size_t>
{
    std::vector<std::size_t> result;
    result.assign(values);
    return result;
}

TEST(sleep_resume, starts_a_new_baseline_and_schedule_after_a_sleep_while_idle)
{
    const std::array script{attempt{.result = process(1)}, attempt{.result = process(2)}, attempt{.result = process(3)},
                            attempt{.result = process(4)}};
    const auto session = run_script(script, second, scripted_sleep{.start = 1400ms, .length = 1h + 300ms});
    EXPECT_EQ(session.capture_starts, starts({0ms, 1000ms, 1h + 2300ms, 1h + 3300ms}));
    EXPECT_EQ(departures(session), counts({0, 1, 0, 1}));
    ASSERT_EQ(session.observations.size(), 4U);
    EXPECT_EQ(session.observations.at(2).since_previous, 1h + 1300ms);
}

TEST(sleep_resume, compares_nothing_with_a_capture_that_the_sleep_interrupted)
{
    const std::array script{attempt{.result = process(1)}, attempt{.result = process(2), .capture = 5ms},
                            attempt{.result = process(3), .capture = 5ms}, attempt{.result = process(4)}};
    const auto session = run_script(script, second, scripted_sleep{.start = 1002ms, .length = 1h});
    EXPECT_EQ(session.capture_starts, starts({0ms, 1000ms, 1h + 1005ms, 1h + 2005ms}));
    EXPECT_EQ(departures(session), counts({0, 0, 0, 1}));
}

TEST(sleep_resume, starts_a_new_baseline_and_schedule_after_a_sleep_during_delivery)
{
    const std::array script{attempt{.result = process(1)}, attempt{.result = process(2), .delivery = 5ms},
                            attempt{.result = process(3)}, attempt{.result = process(4)}};
    const auto session = run_script(script, second, scripted_sleep{.start = 1002ms, .length = 1h});
    EXPECT_EQ(session.capture_starts, starts({0ms, 1000ms, 1h + 1005ms, 1h + 2005ms}));
    EXPECT_EQ(departures(session), counts({0, 1, 0, 1}));
}

TEST(sleep_resume, wakes_a_long_wait_within_a_second)
{
    const std::array script{attempt{.result = process(1)}, attempt{.result = process(2)},
                            attempt{.result = process(3)}};
    const auto session = run_script(script, 60s, scripted_sleep{.start = 5400ms, .length = 1h});
    EXPECT_EQ(session.capture_starts, starts({0ms, 1h + 6000ms, 1h + 66'000ms}));
    EXPECT_EQ(departures(session), counts({0, 0, 1}));
}

TEST(sleep_resume, keeps_the_comparison_and_schedule_after_long_delays_without_sleep)
{
    const std::array script{attempt{.result = process(1), .delivery = 3h + 1ms},
                            attempt{.result = process(2), .capture = 3h + 1ms}, attempt{.result = process(3)}};
    const auto session = run_script(script, second);
    EXPECT_EQ(session.capture_starts, starts({0ms, 3h + 1000ms, 6h + 2000ms}));
    EXPECT_EQ(departures(session), counts({0, 1, 1}));
}

// The script cancels during its last wait, and any capture after that would fail.
TEST(sleep_resume, captures_nothing_more_when_cancelled_together_with_a_resume)
{
    const std::array script{attempt{.result = process(1)}};
    const auto session = run_script(script, second, scripted_sleep{.start = 400ms, .length = 1h});
    EXPECT_EQ(session.asleep, 1h);
    EXPECT_EQ(departures(session), counts({0}));
}

// A constant value lets monitoring tell a resume from any delay between two readings.
TEST(sleep_resume, reads_a_constant_time_asleep_while_the_computer_is_awake)
{
    constexpr int readings = 100'000;
    const auto first = time_asleep();
    EXPECT_GE(first, 0s);
    for (int reading = 0; reading < readings; ++reading)
    {
        ASSERT_EQ(time_asleep(), first);
    }
}
