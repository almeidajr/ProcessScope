#include "collection.h"
#include "monitoring.h"
#include "monitoring_view.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <expected>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

static constexpr std::uint64_t mib = 1048576;

static auto make_view() -> monitoring_view
{
    // Always three hours behind UTC.
    return monitoring_view{*std::chrono::locate_zone("America/Fortaleza")};
}

// Without CPU Usage, as in the first observation.
static auto process(std::uint32_t pid, std::string name) -> observed_process
{
    return {.row = {.info = {.pid = pid, .executable = std::move(name)},
                    .memory = process_memory{.working_set = mib, .private_bytes = 2 * mib},
                    .creation_time = pid},
            .cpu_usage = std::nullopt};
}

static auto process(std::uint32_t pid, std::string name, double cpu_usage) -> observed_process
{
    auto result = process(pid, std::move(name));
    result.cpu_usage = cpu_usage;
    return result;
}

// As in a degraded capture.
static auto bare_process(std::uint32_t pid, std::string name) -> observed_process
{
    return {.row = {.info = {.pid = pid, .executable = std::move(name)}}, .cpu_usage = std::nullopt};
}

// The time also gives the number of the observation, because one completes every second.
static void show_outcome(monitoring_view& view, std::chrono::seconds time,
                         std::expected<observed_snapshot, collection_failure> outcome)
{
    view.observe({.number = static_cast<std::uint64_t>(time.count()) + 1,
                  .completed_at = session_wall_start + time,
                  .since_previous = std::nullopt,
                  .notice = {},
                  .outcome = std::move(outcome)},
                 session_start + time);
}

static void show(monitoring_view& view, std::chrono::seconds time, std::initializer_list<observed_process> processes)
{
    show_outcome(view, time,
                 observed_snapshot{.processes = vector_of(processes), .departures = {}, .cause = std::nullopt});
}

static void show_degraded(monitoring_view& view, std::chrono::seconds time,
                          std::initializer_list<observed_process> processes)
{
    show_outcome(view, time, observed_snapshot{.processes = vector_of(processes), .departures = {}, .cause = denied});
}

static void show_failed(monitoring_view& view, std::chrono::seconds time)
{
    show_outcome(view, time, std::unexpected(collection_failure{.native = denied, .fallback = no_snapshot}));
}

static auto column(const monitoring_view& view, table_column shown) -> std::vector<std::string>
{
    std::vector<std::string> cells;
    std::ranges::transform(view.rows(), std::back_inserter(cells),
                           [shown](const auto& row) { return row.cells.at(std::to_underlying(shown)); });
    return cells;
}

static auto pids(const monitoring_view& view) -> std::vector<std::string>
{
    return column(view, table_column::pid);
}

static auto cpu_usages(const monitoring_view& view) -> std::vector<std::string>
{
    return column(view, table_column::cpu_usage);
}

static auto texts(std::initializer_list<std::string> values) -> std::vector<std::string>
{
    return vector_of(values);
}

TEST(monitoring_view, shows_the_values_of_each_process_as_text)
{
    auto view = make_view();
    auto precise = process(12, "a\tb.exe", 6.25);
    precise.row.memory = process_memory{.working_set = (3 * mib) + (mib / 4), .private_bytes = 1};
    show(view, 0s, {precise});
    ASSERT_EQ(view.rows().size(), 1U);
    EXPECT_EQ(view.rows().front().cells,
              (std::array<std::string, 5>{"a\\u0009b.exe", "12", "6.3%", "3.3", "<0.1"}));
}

TEST(monitoring_view, shows_unavailable_values)
{
    auto view = make_view();
    show_degraded(view, 0s, {bare_process(12, "a.exe")});
    ASSERT_EQ(view.rows().size(), 1U);
    EXPECT_EQ(view.rows().front().cells, (std::array<std::string, 5>{"a.exe", "12", "N/A", "N/A", "N/A"}));
}

TEST(monitoring_view, fills_from_the_first_observation_and_sorts_once_cpu_usage_exists)
{
    auto view = make_view();
    EXPECT_TRUE(view.rows().empty());
    show(view, 0s, {process(1, "a"), process(2, "b"), process(3, "c")});
    EXPECT_EQ(pids(view), texts({"1", "2", "3"}));
    show(view, 1s, {process(1, "a", 1), process(3, "c", 5), process(4, "d", 3)});
    EXPECT_EQ(pids(view), texts({"3", "4", "1"}));
    // The next move is due five seconds after the first sort, not after the first observation.
    show(view, 5s, {process(1, "a", 9), process(3, "c", 5), process(4, "d", 3)});
    EXPECT_EQ(pids(view), texts({"3", "4", "1"}));
    show(view, 6s, {process(1, "a", 9), process(3, "c", 5), process(4, "d", 3)});
    EXPECT_EQ(pids(view), texts({"1", "3", "4"}));
}

TEST(monitoring_view, updates_values_in_place_between_moves)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 5), process(2, "b", 3), process(3, "c", 1)});
    show(view, 4s, {process(4, "d", 90), process(3, "c", 8), process(1, "a", 2)});
    EXPECT_EQ(pids(view), texts({"1", "2", "3"}));
    // The process that ended has no values, and the new one waits.
    EXPECT_EQ(cpu_usages(view), texts({"2.0%", "", "8.0%"}));
    EXPECT_EQ(column(view, table_column::name), texts({"a", "b", "c"}));
    EXPECT_EQ(column(view, table_column::working_set), texts({"1.0", "", "1.0"}));
    show(view, 5s, {process(4, "d", 90), process(3, "c", 8), process(1, "a", 2)});
    EXPECT_EQ(pids(view), texts({"4", "3", "1"}));
    show(view, 9s, {process(1, "a", 99)});
    EXPECT_EQ(pids(view), texts({"4", "3", "1"}));
    show(view, 10s, {process(1, "a", 99)});
    EXPECT_EQ(pids(view), texts({"1"}));
}

TEST(monitoring_view, forgets_a_process_that_ended_before_it_could_join)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 5)});
    show(view, 3s, {process(1, "a", 5), process(2, "b", 3)});
    show(view, 5s, {process(1, "a", 5)});
    EXPECT_EQ(pids(view), texts({"1"}));
}

TEST(monitoring_view, does_not_give_a_row_to_another_process_with_the_same_pid)
{
    auto view = make_view();
    auto reused = process(1, "a", 7);
    reused.row.creation_time = 100;
    show(view, 0s, {process(1, "a", 5)});
    show(view, 1s, {reused});
    EXPECT_EQ(cpu_usages(view), texts({""}));
    // The PID and name would match again, but the process of this row has ended.
    show_degraded(view, 2s, {bare_process(1, "a")});
    EXPECT_EQ(cpu_usages(view), texts({""}));
    show(view, 5s, {reused});
    EXPECT_EQ(cpu_usages(view), texts({"7.0%"}));
}

TEST(monitoring_view, matches_by_name_when_a_creation_time_is_missing)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 5), process(2, "b", 3)});
    show_degraded(view, 1s, {bare_process(1, "a"), bare_process(2, "c")});
    EXPECT_EQ(cpu_usages(view), texts({"N/A", ""}));
}

TEST(monitoring_view, shows_two_processes_with_the_same_pid_in_one_snapshot)
{
    auto view = make_view();
    show_degraded(view, 0s, {bare_process(1, "a"), bare_process(1, "a")});
    show_degraded(view, 1s, {bare_process(1, "a")});
    EXPECT_EQ(cpu_usages(view), texts({"N/A", ""}));
}

TEST(monitoring_view, orders_by_the_cpu_usage_shown_then_name_then_pid)
{
    auto view = make_view();
    show(view, 0s,
         {process(1, "d", 0), process(2, "e", 0.01), process(3, "c", 0.09), process(4, "\u00e9", 2.04),
          process(5, "\u00c9", 1.96), process(6, "Z", 2.01), process(7, "b", 2.02), process(9, "B", 2.03),
          process(8, "b", 1.99), process(10, "a"), process(11, "y", 100), process(12, "x", 9)});
    EXPECT_EQ(pids(view), texts({"11", "12", "7", "8", "9", "6", "5", "4", "3", "2", "1", "10"}));
    EXPECT_EQ(cpu_usages(view), texts({"100.0%", "9.0%", "2.0%", "2.0%", "2.0%", "2.0%", "2.0%", "2.0%", "<0.1%",
                                       "<0.1%", "0.0%", "N/A"}));
}

TEST(monitoring_view, sorts_by_the_original_name)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1), process(2, "\t", 1), process(3, "[", 1)});
    EXPECT_EQ(column(view, table_column::name), texts({"\\u0009", "[", "a"}));
}

TEST(monitoring_view, keeps_the_order_while_no_process_has_cpu_usage)
{
    auto view = make_view();
    show(view, 0s, {process(3, "c", 1), process(2, "b", 2), process(1, "a", 3)});
    show_degraded(view, 5s, {bare_process(5, "a"), bare_process(4, "z"), bare_process(3, "c"), bare_process(1, "a")});
    EXPECT_EQ(pids(view), texts({"1", "3", "4", "5"}));
}

TEST(monitoring_view, keeps_the_table_after_a_failed_observation)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 5), process(2, "b", 3)});
    const auto status = view.status_text();
    show_failed(view, 1s);
    EXPECT_EQ(cpu_usages(view), texts({"5.0%", "3.0%"}));
    EXPECT_EQ(view.status_text(), status);
}

TEST(monitoring_view, describes_the_last_observation_in_the_status_line)
{
    auto view = make_view();
    EXPECT_EQ(view.status_text(), "Reading processes\u2026");
    show_failed(view, 0s);
    EXPECT_EQ(view.status_text(), "Reading processes\u2026");
    show(view, 1s, {process(1, "a"), process(2, "b")});
    EXPECT_EQ(view.status_text(),
              "Processes: 2  \u2022  Updated: 11:00:01  \u2022  CPU Usage appears after the next observation");
    // The table still shows the row of the process that ended.
    show(view, 2s, {process(1, "a", 1)});
    EXPECT_EQ(view.status_text(), "Processes: 1  \u2022  Updated: 11:00:02");
    // The next observation can be degraded too, so nothing is promised.
    show_degraded(view, 3s, {bare_process(1, "a")});
    EXPECT_EQ(view.status_text(), "Processes: 1  \u2022  Updated: 11:00:03");
}

TEST(monitoring_view, counts_skipped_observations_for_five_seconds)
{
    auto view = make_view();
    const auto one = process(1, "a", 1);
    show(view, 0s, {one});
    show(view, 4s, {one});
    EXPECT_EQ(view.status_text(), "Processes: 1  \u2022  Updated: 11:00:04  \u2022  Skipped observations: 3");
    for (const auto time : {5s, 6s, 7s, 8s})
    {
        show(view, time, {one});
        EXPECT_TRUE(view.status_text().ends_with("Skipped observations: 3"));
    }
    show(view, 9s, {one});
    EXPECT_EQ(view.status_text(), "Processes: 1  \u2022  Updated: 11:00:09");
    show(view, 11s, {one});
    EXPECT_TRUE(view.status_text().ends_with("Skipped observations: 1"));
}
