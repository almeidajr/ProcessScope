#include "monitoring.h"
#include "capture_failure.h"
#include "collection.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <expected>
#include <functional>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

using namespace std::chrono_literals;
using std::chrono::milliseconds;

struct attempt
{
    collection_result result = measured_snapshot{};
    milliseconds capture{};
    milliseconds delivery{};
};

// Runs the real loop on a simulated clock and cancels when the last scripted attempt is delivered.
class scripted_session
{
  public:
    explicit scripted_session(std::vector<attempt> script) : attempts(std::move(script))
    {
    }

    void run(milliseconds interval)
    {
        run_monitoring(interval, cancellation.get_token(), std::bind_front(&scripted_session::deliver, this),
                       {.capture = std::bind_front(&scripted_session::capture, this),
                        .now = [this] -> std::chrono::steady_clock::time_point { return now; },
                        .wall_clock = [this] -> std::chrono::system_clock::time_point { return wall_start + std::chrono::duration_cast<milliseconds>(now - start); },
                        .wait = std::bind_front(&scripted_session::wait, this)});
    }

    static constexpr std::chrono::sys_days wall_start{std::chrono::year{2026} / 12 / 29};
    std::stop_source cancellation;
    std::vector<milliseconds> capture_starts;
    std::vector<monitoring_observation> observations;

  private:
    auto capture() -> collection_result
    {
        const auto& current = attempts.at(capture_starts.size());
        capture_starts.push_back(std::chrono::duration_cast<milliseconds>(now - start));
        now += current.capture;
        return current.result;
    }
    void deliver(monitoring_observation observation)
    {
        observations.push_back(std::move(observation));
        now += attempts.at(observations.size() - 1).delivery;
        if (observations.size() == attempts.size())
        {
            cancellation.request_stop();
        }
    }
    void wait(const std::stop_token& token, std::chrono::steady_clock::time_point until)
    {
        if (!token.stop_requested())
        {
            now = std::max(now, until);
        }
    }

    static constexpr std::chrono::steady_clock::time_point start{std::chrono::hours{5}};
    std::chrono::steady_clock::time_point now = start;
    std::vector<attempt> attempts;
};

TEST(monitoring, captures_immediately_then_at_each_interval)
{
    scripted_session session{{{.capture = 5ms}, {.capture = 8ms}, {}}};
    session.run(1000ms);
    EXPECT_EQ(session.capture_starts, (std::vector{0ms, 1000ms, 2000ms}));
    ASSERT_EQ(session.observations.size(), 3U);
    EXPECT_EQ(session.observations.at(0).number, 1U);
    EXPECT_EQ(session.observations.at(1).number, 2U);
    EXPECT_EQ(session.observations.at(2).number, 3U);
    EXPECT_EQ(session.observations.at(0).since_previous, std::nullopt);
    EXPECT_EQ(session.observations.at(1).since_previous, 1003ms);
    EXPECT_EQ(session.observations.at(2).since_previous, 992ms);
    EXPECT_EQ(session.observations.at(1).completed_at, scripted_session::wall_start + 1008ms);
}

TEST(monitoring, skips_starts_missed_by_slow_captures_and_consumers)
{
    scripted_session session{{{.capture = 2400ms}, {.delivery = 1700ms}, {.capture = 600ms, .delivery = 600ms}, {}}};
    session.run(1000ms);
    EXPECT_EQ(session.capture_starts, (std::vector{0ms, 3000ms, 5000ms, 7000ms}));
    ASSERT_EQ(session.observations.size(), 4U);
    EXPECT_EQ(session.observations.back().number, 4U);
}

TEST(monitoring, uses_a_start_that_falls_exactly_when_the_previous_attempt_ends)
{
    scripted_session session{{{.capture = 1000ms}, {.capture = 1500ms, .delivery = 500ms}, {.capture = 1001ms}, {}}};
    session.run(1000ms);
    EXPECT_EQ(session.capture_starts, (std::vector{0ms, 1000ms, 3000ms, 5000ms}));
}

TEST(monitoring, rejects_intervals_below_the_minimum_without_capturing)
{
    scripted_session session{{{}}};
    EXPECT_THROW(session.run(99ms), std::invalid_argument);
    EXPECT_THROW(session.run(-1000ms), std::invalid_argument);
    EXPECT_TRUE(session.capture_starts.empty());
    session.run(100ms);
    EXPECT_EQ(session.observations.size(), 1U);
}

static constexpr native_failure denied{.operation = native_operation::query, .status = -1};
static constexpr windows_failure no_snapshot{.operation = windows_operation::create_snapshot, .error = 5};

TEST(monitoring, delivers_every_outcome_and_retries_at_the_next_start)
{
    const listed_processes listed{{.pid = 4, .executable = "System"}};
    const measured_processes measured{{.info = {.pid = 8, .executable = "a.exe"}, .memory = {.working_set = 1}}};
    const auto failed = std::unexpected(collection_failure{.native = denied, .fallback = no_snapshot});
    scripted_session session{{{.result = failed},
                              {.result = fallback_snapshot{listed, denied}},
                              {.result = measured_snapshot{measured}},
                              {.result = failed}}};
    session.run(1000ms);
    EXPECT_EQ(session.capture_starts, (std::vector{0ms, 1000ms, 2000ms, 3000ms}));
    ASSERT_EQ(session.observations.size(), 4U);
    const auto& first = session.observations.at(0).result;
    ASSERT_FALSE(first);
    EXPECT_EQ(std::get<native_failure>(first.error().native).status, denied.status);
    EXPECT_EQ(std::get<windows_failure>(first.error().fallback).error, no_snapshot.error);
    const auto& degraded = std::get<fallback_snapshot>(session.observations.at(1).result.value());
    EXPECT_EQ(degraded.rows().at(0).executable, "System");
    EXPECT_EQ(std::get<native_failure>(degraded.native()).status, denied.status);
    const auto& successful = std::get<measured_snapshot>(session.observations.at(2).result.value());
    EXPECT_EQ(successful.rows.at(0).info.executable, "a.exe");
    EXPECT_FALSE(session.observations.at(3).result);
    EXPECT_EQ(session.observations.at(3).number, 4U);
    EXPECT_EQ(session.observations.at(3).since_previous, 1000ms);
}

TEST(monitoring, captures_nothing_when_already_cancelled)
{
    scripted_session session{{{}}};
    session.cancellation.request_stop();
    session.cancellation.request_stop();
    session.run(1000ms);
    EXPECT_TRUE(session.capture_starts.empty());
    EXPECT_TRUE(session.observations.empty());
}

TEST(monitoring, discards_a_capture_cancelled_while_it_runs)
{
    std::stop_source cancellation;
    int captures = 0;
    int deliveries = 0;
    const auto capture = [&] -> collection_result {
        if (++captures == 2)
        {
            cancellation.request_stop();
            cancellation.request_stop();
        }
        return measured_snapshot{};
    };
    run_monitoring(
        100ms, cancellation.get_token(), [&](const auto&) -> void { ++deliveries; },
        {.capture = capture, .wait = [](const auto&, auto) -> void {}});
    EXPECT_EQ(captures, 2);
    EXPECT_EQ(deliveries, 1);
}

// Uses the production clocks and wait. A wait that missed the request would hang until the CTest timeout.
TEST(monitoring, wakes_an_idle_wait_when_another_thread_cancels)
{
    std::stop_source cancellation;
    std::jthread other;
    int deliveries = 0;
    run_monitoring(
        milliseconds::max(), cancellation.get_token(),
        [&](const auto&) -> void {
            ++deliveries;
            other = std::jthread{[&cancellation] -> void {
                cancellation.request_stop();
                cancellation.request_stop();
            }};
        },
        {.capture = [] -> collection_result { return measured_snapshot{}; }});
    EXPECT_EQ(deliveries, 1);
}

TEST(monitoring, waits_until_the_scheduled_time)
{
    const auto start = std::chrono::steady_clock::now() + 1ms;
    wait_for_start({}, start);
    EXPECT_GE(std::chrono::steady_clock::now(), start);
}

TEST(monitoring, schedules_the_longest_interval_in_the_far_future)
{
    std::stop_source cancellation;
    std::chrono::steady_clock::time_point next;
    run_monitoring(
        milliseconds::max(), cancellation.get_token(), [](const auto&) -> void {},
        {.capture = [] -> collection_result { return measured_snapshot{}; },
         .wait =
             [&](const auto&, auto start) -> void {
                 next = start;
                 cancellation.request_stop();
             }});
    EXPECT_GT(next, std::chrono::steady_clock::now() + std::chrono::years{100});
}

TEST(monitoring, stops_when_a_capture_or_the_consumer_throws)
{
    int captures = 0;
    const auto capture = [&] -> collection_result {
        ++captures;
        return measured_snapshot{};
    };
    const auto broken_capture = [] -> collection_result { throw std::runtime_error{"capture"}; };
    const auto broken_consumer = [](const auto&) -> void { throw std::runtime_error{"consumer"}; };
    EXPECT_THROW(run_monitoring(100ms, {}, broken_consumer, {.capture = capture}), std::runtime_error);
    EXPECT_EQ(captures, 1);
    EXPECT_THROW(run_monitoring(100ms, {}, broken_consumer, {.capture = broken_capture}), std::runtime_error);
}
