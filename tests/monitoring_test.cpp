#include "capture_failure.h"
#include "clock.h"
#include "collection.h"
#include "monitoring.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <expected>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <system_error>
#include <thread>

using namespace std::chrono_literals;
using std::chrono::milliseconds;

static constexpr auto second = 1000ms;

TEST(monitoring, captures_immediately_then_at_each_interval)
{
    const std::array script{attempt{.capture = 5ms}, attempt{.capture = 8ms}, attempt{}};
    const auto session = run_script(script, second);
    EXPECT_EQ(session.capture_starts, vector_of({0ms, 1000ms, 2000ms}));
    ASSERT_EQ(session.observations.size(), 3U);
    EXPECT_EQ(session.observations.at(0).number, 1U);
    EXPECT_EQ(session.observations.at(1).number, 2U);
    EXPECT_EQ(session.observations.at(2).number, 3U);
    EXPECT_EQ(session.observations.at(0).since_previous, std::nullopt);
    EXPECT_EQ(session.observations.at(1).since_previous, 1003ms);
    EXPECT_EQ(session.observations.at(2).since_previous, 992ms);
    EXPECT_EQ(session.observations.at(1).completed_at, session_wall_start + 1008ms);
}

TEST(monitoring, skips_starts_missed_by_slow_captures_and_consumers)
{
    const std::array script{attempt{.capture = 2400ms}, attempt{.delivery = 1700ms},
                            attempt{.capture = 600ms, .delivery = 600ms}, attempt{}};
    const auto session = run_script(script, second);
    EXPECT_EQ(session.capture_starts, vector_of({0ms, 3000ms, 5000ms, 7000ms}));
    ASSERT_EQ(session.observations.size(), 4U);
    EXPECT_EQ(session.observations.back().number, 4U);
}

TEST(monitoring, uses_a_start_that_falls_exactly_when_the_previous_attempt_ends)
{
    const std::array script{attempt{.capture = 1000ms}, attempt{.capture = 1500ms, .delivery = 500ms},
                            attempt{.capture = 1000ms + 1ns}, attempt{}};
    EXPECT_EQ(run_script(script, second).capture_starts, vector_of({0ms, 1000ms, 3000ms, 5000ms}));
}

TEST(monitoring, rejects_intervals_below_the_minimum_without_capturing)
{
    // An empty script would fail on any capture.
    EXPECT_THROW(run_script({}, 99ms), std::invalid_argument);
    EXPECT_THROW(run_script({}, -1000ms), std::invalid_argument);
}

TEST(monitoring, accepts_the_minimum_interval)
{
    const std::array script{attempt{}, attempt{}};
    EXPECT_EQ(run_script(script, 100ms).capture_starts, vector_of({0ms, 100ms}));
}

TEST(monitoring, delivers_every_outcome_and_retries_at_the_next_start)
{
    collected_snapshot listed{.rows = {}, .cause = denied};
    listed.rows.push_back({.info = {.pid = 4, .executable = "System"}});
    collected_snapshot measured;
    measured.rows.push_back(
        {.info = {.pid = 4, .executable = "System"}, .memory = process_memory{.working_set = 1, .private_bytes = 2}});
    const attempt failed{.result = std::unexpected(collection_failure{.native = denied, .fallback = no_snapshot})};
    const std::array script{failed, attempt{.result = listed}, attempt{.result = measured}, failed};
    const auto session = run_script(script, second);
    EXPECT_EQ(session.capture_starts, vector_of({0ms, 1000ms, 2000ms, 3000ms}));
    ASSERT_EQ(session.observations.size(), 4U);
    const auto& first = session.observations.at(0).outcome;
    ASSERT_FALSE(first);
    EXPECT_EQ(std::get<native_failure>(first.error().native).status, denied.status);
    EXPECT_EQ(std::get<windows_failure>(first.error().fallback).error, no_snapshot.error);
    const auto& degraded = session.observations.at(1).outcome.value();
    EXPECT_EQ(degraded.processes.at(0).row.info.executable, "System");
    EXPECT_EQ(degraded.cause, capture_failure{denied});
    EXPECT_EQ(session.observations.at(1).since_previous, 1000ms);
    const auto& successful = session.observations.at(2).outcome.value();
    const auto private_bytes =
        successful.processes.at(0).row.memory.transform([](const auto& memory) { return memory.private_bytes; });
    EXPECT_EQ(private_bytes, 2U);
    EXPECT_FALSE(session.observations.at(3).outcome);
    EXPECT_EQ(session.observations.at(3).number, 4U);
    EXPECT_EQ(session.observations.at(3).since_previous, 1000ms);
}

static auto count_deliveries(const std::stop_source& cancellation, milliseconds interval, const monitoring_api& api,
                             const auto& action) -> int
{
    int deliveries = 0;
    const auto count = [&deliveries, &action](const monitoring_observation& /*observation*/) {
        ++deliveries;
        action();
    };
    run_monitoring({.interval = interval, .cancellation = cancellation.get_token(), .consumer = count}, api);
    return deliveries;
}

static void idle()
{
    // These tests need no action during a delivery.
}

static auto empty_capture() -> collection_result
{
    return collected_snapshot{};
}

TEST(monitoring, captures_nothing_when_already_cancelled)
{
    const std::stop_source cancellation;
    std::stop_source request = cancellation;
    request.request_stop();
    request.request_stop();
    const auto unexpected = [] {
        ADD_FAILURE() << "capture after cancellation";
        return empty_capture();
    };
    EXPECT_EQ(count_deliveries(cancellation, second, {.capture = unexpected}, idle), 0);
}

TEST(monitoring, captures_nothing_more_when_the_consumer_cancels)
{
    std::stop_source cancellation;
    int captures = 0;
    const auto capture = [&captures] {
        ++captures;
        return empty_capture();
    };
    const auto cancel = [&cancellation] {
        cancellation.request_stop();
        cancellation.request_stop();
    };
    EXPECT_EQ(count_deliveries(cancellation, minimum_monitoring_interval, {.capture = capture}, cancel), 1);
    EXPECT_EQ(captures, 1);
}

TEST(monitoring, discards_a_capture_cancelled_while_it_runs)
{
    std::stop_source cancellation;
    const auto capture = [&cancellation] {
        cancellation.request_stop();
        cancellation.request_stop();
        return empty_capture();
    };
    EXPECT_EQ(count_deliveries(cancellation, second, {.capture = capture}, idle), 0);
}

// A wait that missed the request would hang until the CTest timeout.
TEST(monitoring, wakes_an_idle_wait_when_another_thread_cancels)
{
    std::stop_source cancellation;
    std::jthread other;
    const auto cancel_elsewhere = [&other, &cancellation] {
        other = std::jthread{[&cancellation] {
            cancellation.request_stop();
            cancellation.request_stop();
        }};
    };
    EXPECT_EQ(count_deliveries(cancellation, milliseconds::max(), {.capture = &empty_capture}, cancel_elsewhere), 1);
}

TEST(monitoring, waits_until_the_scheduled_time)
{
    const auto start = std::chrono::steady_clock::now() + 1ms;
    monitoring_clock{}.wait({}, start);
    EXPECT_GE(std::chrono::steady_clock::now(), start);
}

TEST(monitoring, schedules_the_longest_interval_in_the_far_future)
{
    std::stop_source cancellation;
    auto now = session_start;
    static constexpr auto century = 876'600h;
    // The first wait lasts 100 years. The second shows that the next start is still ahead.
    const auto wait = [&now, &cancellation](const std::stop_token& /*token*/,
                                            std::chrono::steady_clock::time_point /*start*/) {
        if (now != session_start)
        {
            cancellation.request_stop();
        }
        now = session_start + century;
    };
    const monitoring_api api{.capture = &empty_capture, .clock = {.now = [&now] { return now; }, .wait = wait}};
    EXPECT_EQ(count_deliveries(cancellation, milliseconds::max(), api, idle), 1);
}

[[noreturn]] static void reject_observation(const monitoring_observation& /*observation*/)
{
    throw std::system_error{std::make_error_code(std::errc::io_error), "consumer"};
}

TEST(monitoring, stops_when_the_consumer_throws)
{
    const std::array script{attempt{}, attempt{}};
    auto session = make_session(script);
    const monitoring_session rejecting{.interval = second, .cancellation = {}, .consumer = &reject_observation};
    EXPECT_THROW(run_monitoring(rejecting, scripted_api(session)), std::system_error);
    EXPECT_EQ(session.capture_starts.size(), 1U);
}

TEST(monitoring, stops_when_a_capture_throws)
{
    const auto fail = [] -> collection_result {
        throw std::system_error{std::make_error_code(std::errc::io_error), "capture"};
    };
    EXPECT_THROW(count_deliveries(std::stop_source{}, second, {.capture = fail}, idle), std::system_error);
}
