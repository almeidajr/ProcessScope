#include "monitoring_view.h"
#include "monitoring_view_test_support.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>

using namespace std::chrono_literals;

static constexpr auto skipped_display_time = 5s;

TEST(monitoring_view, shows_the_values_of_each_process_as_text)
{
    auto view = make_view();
    constexpr double tie = 1.25;
    auto one = process(1, "a\tb.exe", tie);
    one.row.memory = process_memory{.working_set = (3 * mib) + (mib / 4), .private_bytes = 1};
    show(view, 0s, {one});
    ASSERT_EQ(view.rows().size(), 1U);
    EXPECT_EQ(view.rows().front().cells, (std::array<std::string, 5>{"a\\u0009b.exe", "1", "1.3%", "3.3", "<0.1"}));
}

TEST(monitoring_view, shows_unavailable_values)
{
    auto view = make_view();
    show_degraded(view, 0s, {bare_process(1, "a.exe")});
    ASSERT_EQ(view.rows().size(), 1U);
    EXPECT_EQ(view.rows().front().cells, (std::array<std::string, 5>{"a.exe", "1", "N/A", "N/A", "N/A"}));
}

TEST(monitoring_view, fills_from_the_first_observation_and_sorts_once_cpu_usage_exists)
{
    auto view = make_view();
    EXPECT_TRUE(view.rows().empty());
    show(view, 0s, {process(1, "a"), process(2, "b"), process(3, "c")});
    EXPECT_EQ(pids(view), texts({"1", "2", "3"}));
    show(view, 1s, {process(1, "a", 1), process(3, "c", 3), process(4, "d", 2)});
    EXPECT_EQ(pids(view), texts({"3", "4", "1", "2"}));
    // The next move is due five seconds after the first sort, not after the first observation.
    show(view, move_interval, {process(1, "a", 4), process(3, "c", 3), process(4, "d", 2)});
    EXPECT_EQ(pids(view), texts({"3", "4", "1", "2"}));
    show(view, move_interval + 1s, {process(1, "a", 4), process(3, "c", 3), process(4, "d", 2)});
    EXPECT_EQ(pids(view), texts({"1", "3", "4"}));
}

TEST(monitoring_view, fills_in_the_order_of_the_names_without_cpu_usage)
{
    const auto shows = {show, show_degraded};
    for (const auto show_first : shows)
    {
        auto view = make_view();
        show_first(view, 0s, {process(1, "c"), process(2, "a"), process(3, "B")});
        EXPECT_EQ(names(view), texts({"a", "B", "c"}));
        // Later ones join at the end.
        show_degraded(view, move_interval, {process(1, "c"), process(2, "a"), process(3, "B"), process(4, "b")});
        EXPECT_EQ(names(view), texts({"a", "B", "c", "b (new)"}));
    }
}

TEST(monitoring_view, updates_values_in_place_between_moves)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 3), process(2, "b", 2), process(3, "c", 1)});
    show(view, 4s, {process(4, "d", 4), process(3, "c", 3), process(1, "a", 2)});
    EXPECT_EQ(pids(view), texts({"1", "2", "3"}));
    // The process that ended has no values, and the new one waits.
    EXPECT_EQ(cpu_usages(view), texts({"2.0%", "", "3.0%"}));
    EXPECT_EQ(names(view), texts({"a", "b (ended)", "c"}));
    EXPECT_EQ(column(view, table_column::working_set), texts({"1.0", "", "1.0"}));
}

TEST(monitoring_view, adds_and_removes_rows_only_when_they_move)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 3), process(2, "b", 2)});
    show(view, 1s, {process(1, "a", 3), process(3, "c", 4)});
    EXPECT_EQ(pids(view), texts({"1", "2"}));
    show(view, move_interval, {process(1, "a", 3), process(3, "c", 4)});
    EXPECT_EQ(pids(view), texts({"3", "1"}));
    show(view, move_interval + 1s, {process(1, "a", 3)});
    EXPECT_EQ(pids(view), texts({"3", "1"}));
    show(view, 2 * move_interval, {process(1, "a", 3)});
    EXPECT_EQ(pids(view), texts({"1"}));
}

TEST(monitoring_view, keeps_an_ended_row_until_the_first_move_after_three_seconds)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 3), process(2, "b", 2)});
    show(view, 4s, {process(2, "b", 2)});
    EXPECT_EQ(names(view), texts({"a (ended)", "b"}));
    // Without its values, the ended row moves to the end.
    show(view, move_interval, {process(2, "b", 2)});
    EXPECT_EQ(names(view), texts({"b", "a (ended)"}));
    show(view, 2 * move_interval, {process(2, "b", 2)});
    EXPECT_EQ(names(view), texts({"b"}));
}

TEST(monitoring_view, removes_ended_rows_only_when_they_are_due_even_if_the_user_moves_the_rows)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 3), process(2, "b", 2)});
    show(view, 1s, {process(2, "b", 2)});
    show(view, 3s, {process(2, "b", 2)});
    view.move_rows(session_start + 3s);
    EXPECT_EQ(names(view), texts({"b", "a (ended)"}));
    // Marks have no timer, so nothing is due before the next observation.
    view.sort_by(table_column::name, session_start + 1s + mark_time);
    EXPECT_EQ(names(view), texts({"a (ended)", "b"}));
    show_failed(view, 1s + mark_time);
    view.move_rows(session_start + 1s + mark_time);
    EXPECT_EQ(names(view), texts({"a (ended)", "b"}));
    show(view, move_interval, {process(2, "b", 2)});
    EXPECT_EQ(names(view), texts({"a (ended)", "b"}));
    view.move_rows(session_start + move_interval);
    EXPECT_EQ(names(view), texts({"b"}));
}

TEST(monitoring_view, keeps_ended_rows_last_in_both_directions)
{
    using enum table_column;
    const auto columns = {cpu_usage, working_set, private_bytes};
    for (const auto column : columns)
    {
        auto view = make_view();
        show(view, 0s, {process(1, "z", 3), process(2, "x", 2), process(3, "y", 1)});
        // The ended rows have no text in this column, and the bare one says that it has no value.
        show(view, 1s, {process(3, "y", 1), bare_process(4, "yy")});
        view.sort_by(column, session_start + 1s);
        EXPECT_EQ(pids(view), texts({"3", "2", "4", "1"}));
        view.sort_by(column, session_start + 1s);
        EXPECT_EQ(pids(view), texts({"3", "2", "4", "1"}));
    }
}

TEST(monitoring_view, does_not_sort_by_the_former_values_of_ended_rows)
{
    auto view = make_view();
    show(view, 0s, {process(3, "c", 3), process(2, "b", 2), process(1, "a", 1)});
    show_degraded(view, 1s, {bare_process(2, "b"), bare_process(1, "a")});
    view.move_rows(session_start + 1s);
    EXPECT_EQ(names(view), texts({"c (ended)", "b", "a"}));
}

TEST(monitoring_view, marks_a_new_process_for_three_seconds_after_it_joins)
{
    auto view = make_view();
    const auto processes = {process(1, "a", 2), process(2, "b", 1)};
    show(view, 0s, {process(1, "a", 2)});
    show(view, 1s, processes);
    EXPECT_EQ(names(view), texts({"a"}));
    show(view, move_interval, processes);
    EXPECT_EQ(names(view), texts({"a", "b (new)"}));
    show(view, move_interval + 2s, processes);
    EXPECT_EQ(names(view), texts({"a", "b (new)"}));
    // After a failure the table is frozen.
    show_failed(view, move_interval + mark_time);
    EXPECT_EQ(names(view), texts({"a", "b (new)"}));
    show(view, move_interval + mark_time + 1s, processes);
    EXPECT_EQ(names(view), texts({"a", "b"}));
}

TEST(monitoring_view, marks_a_new_process_from_the_moment_the_user_moves_the_rows)
{
    auto view = make_view();
    const auto processes = {process(1, "a", 2), process(2, "b", 1)};
    show(view, 0s, {process(1, "a", 2)});
    show(view, 1s, processes);
    constexpr auto between_observations = 1500ms;
    view.move_rows(session_start + between_observations);
    EXPECT_EQ(names(view), texts({"a", "b (new)"}));
    show(view, 1s + mark_time, processes);
    EXPECT_EQ(names(view), texts({"a", "b (new)"}));
    show(view, 2s + mark_time, processes);
    EXPECT_EQ(names(view), texts({"a", "b"}));
}

TEST(monitoring_view, marks_a_new_process_that_ends_as_ended)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 2)});
    show(view, move_interval, {process(1, "a", 2), process(2, "b", 1)});
    show(view, move_interval + 1s, {process(1, "a", 2)});
    EXPECT_EQ(names(view), texts({"a", "b (ended)"}));
    show(view, move_interval + mark_time, {process(1, "a", 2)});
    EXPECT_EQ(names(view), texts({"a", "b (ended)"}));
}

TEST(monitoring_view, marks_nothing_in_the_first_snapshot)
{
    auto view = make_view();
    show_failed(view, 0s);
    show(view, 1s, {process(1, "a", 1)});
    view.move_rows(session_start + 1s);
    EXPECT_EQ(names(view), texts({"a"}));
}

TEST(monitoring_view, marks_changes_after_skipped_observations_sleep_a_failure_and_a_pause)
{
    const auto show_nothing = [](monitoring_view&) { /* Skipped observations and sleep only take time. */ };
    const auto show_failure = [](monitoring_view& view) { show_failed(view, 1h - 1s); };
    const auto pause = [](monitoring_view& view) {
        view.pause_or_resume(session_start + 1s);
        view.pause_or_resume(session_start + 1h - 1s);
    };
    const std::initializer_list<void (*)(monitoring_view&)> interruptions = {show_nothing, show_failure, pause};
    for (const auto interrupt : interruptions)
    {
        auto view = make_view();
        show(view, 0s, {process(1, "a", 2), process(2, "b", 1)});
        interrupt(view);
        show(view, 1h, {process(1, "a", 2), process(3, "c", 1)});
        EXPECT_EQ(names(view), texts({"a", "c (new)", "b (ended)"}));
    }
}

TEST(monitoring_view, shows_both_processes_of_a_reused_pid_with_the_ended_one_first)
{
    auto view = make_view();
    auto reused = process(1, "a", 2);
    reused.row.creation_time = 2;
    show(view, 0s, {process(1, "a", 1), process(2, "b", 1)});
    view.set_position({.selected = 0, .focused = 0});
    show(view, 1s, {reused, process(2, "b", 1)});
    const auto columns = {table_column::name, table_column::pid};
    for (const auto column : columns)
    {
        view.sort_by(column, session_start + 1s);
        EXPECT_EQ(names(view), texts({"a (ended)", "a (new)", "b"}));
        EXPECT_EQ(view.position().selected, 0U);
        view.sort_by(column, session_start + 1s);
        EXPECT_EQ(names(view), texts({"b", "a (ended)", "a (new)"}));
        EXPECT_EQ(view.position().selected, 1U);
    }
}

static auto without_creation_time(observed_process process) -> observed_process
{
    process.row.creation_time.reset();
    return process;
}

TEST(monitoring_view, marks_a_process_that_may_have_restarted_until_three_seconds_after_the_last_doubt)
{
    auto view = make_view();
    const auto known = process(1, "a", 1);
    const auto unknown = without_creation_time(known);
    show(view, 0s, {known});
    show(view, 1s, {unknown});
    EXPECT_EQ(names(view), texts({"a (may have restarted)"}));
    EXPECT_EQ(cpu_usages(view), texts({"1.0%"}));
    show(view, 2s, {unknown});
    // The last known creation time confirms the process again.
    show(view, 4s, {known});
    EXPECT_EQ(names(view), texts({"a (may have restarted)"}));
    show(view, 2s + mark_time, {known});
    EXPECT_EQ(names(view), texts({"a"}));
}

TEST(monitoring_view, marks_a_process_whose_first_known_creation_time_is_new)
{
    auto view = make_view();
    show(view, 0s, {without_creation_time(process(1, "a", 1))});
    show(view, 1s, {process(1, "a", 1)});
    EXPECT_EQ(names(view), texts({"a (may have restarted)"}));
}

TEST(monitoring_view, keeps_the_mark_of_a_new_process_that_may_have_restarted)
{
    auto view = make_view();
    const auto unknown = without_creation_time(process(1, "a", 1));
    show(view, 0s, {});
    show(view, move_interval, {unknown});
    show(view, move_interval + 1s, {unknown});
    EXPECT_EQ(names(view), texts({"a (new)"}));
    show(view, move_interval + mark_time, {unknown});
    EXPECT_EQ(names(view), texts({"a (may have restarted)"}));
}

TEST(monitoring_view, never_marks_pid_zero_as_restarted)
{
    auto view = make_view();
    const auto idle = without_creation_time(process(0, "[System Process]", 1));
    show(view, 0s, {idle});
    show(view, 1s, {idle});
    EXPECT_EQ(names(view), texts({"[System Process]"}));
}

TEST(monitoring_view, says_once_that_processes_may_have_restarted_in_a_degraded_capture)
{
    auto view = make_view();
    const auto unknown = without_creation_time(process(1, "a", 1));
    show_degraded(view, 0s, {bare_process(1, "a")});
    // There is nothing to compare it with.
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:00");
    show_degraded(view, 1s, {bare_process(1, "a")});
    EXPECT_EQ(names(view), texts({"a"}));
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:01  \u{2022}  Processes may have restarted");
    // Only one of the compared captures is normal.
    show(view, 2s, {unknown});
    EXPECT_EQ(names(view), texts({"a"}));
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:02");
    // The table still shows the snapshot from before the failure.
    show_failed(view, 3s);
    show(view, 4s, {unknown});
    EXPECT_EQ(names(view), texts({"a (may have restarted)"}));
}

TEST(monitoring_view, forgets_a_process_that_ended_before_it_could_join)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1)});
    show(view, 3s, {process(1, "a", 1), process(2, "b", 1)});
    show(view, move_interval, {process(1, "a", 1)});
    EXPECT_EQ(pids(view), texts({"1"}));
}

TEST(monitoring_view, does_not_give_a_row_to_another_process_with_the_same_pid)
{
    auto view = make_view();
    auto reused = process(1, "a", 2);
    reused.row.creation_time = 2;
    show(view, 0s, {process(1, "a", 1)});
    show(view, 1s, {reused});
    EXPECT_EQ(cpu_usages(view), texts({""}));
    // The PID and name match again, but the process of this row has ended.
    show_degraded(view, 2s, {bare_process(1, "a")});
    EXPECT_EQ(cpu_usages(view), texts({""}));
    show(view, move_interval, {reused});
    EXPECT_EQ(cpu_usages(view), texts({"2.0%"}));
}

TEST(monitoring_view, matches_by_name_when_a_creation_time_is_missing)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 2), process(2, "b", 1)});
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

TEST(monitoring_view, keeps_the_table_after_a_failed_observation)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 2), process(2, "b", 1)});
    const auto status = view.status_text();
    show_failed(view, 1s);
    EXPECT_EQ(cpu_usages(view), texts({"2.0%", "1.0%"}));
    EXPECT_EQ(view.status_text(), status);
}

TEST(monitoring_view, describes_the_last_observation_in_the_status_line)
{
    auto view = make_view();
    EXPECT_EQ(view.status_text(), "Reading processes\u{2026}");
    show_failed(view, 0s);
    EXPECT_EQ(view.status_text(), "Reading processes\u{2026}");
    show(view, 1s, {process(1, "a"), process(2, "b")});
    EXPECT_EQ(view.status_text(),
              "Processes: 2  \u{2022}  Updated: 11:00:01  \u{2022}  CPU Usage appears after the next observation");
    // The table still shows the row of the process that ended.
    show(view, 2s, {process(1, "a", 1)});
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:02");
    // The next observation can be degraded too, so nothing is promised.
    show_degraded(view, 3s, {bare_process(1, "a")});
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:03  \u{2022}  Processes may have restarted");
}

TEST(monitoring_view, counts_the_processes_that_wait_to_join_in_the_status_line)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1)});
    show(view, 1s, {process(1, "a", 1), process(2, "b", 1), process(3, "c", 1)});
    EXPECT_EQ(view.status_text(), "Processes: 3  \u{2022}  Updated: 11:00:01  \u{2022}  New processes waiting: 2");
    view.move_rows(session_start + 1s);
    EXPECT_EQ(view.status_text(), "Processes: 3  \u{2022}  Updated: 11:00:01");
}

TEST(monitoring_view, counts_skipped_observations_for_five_seconds)
{
    auto view = make_view();
    const auto one = process(1, "a", 1);
    show(view, 0s, {one});
    show(view, 3s, {one});
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:03  \u{2022}  Skipped observations: 2");
    const auto times = {4s, 5s, 6s, 7s};
    for (const auto time : times)
    {
        show(view, time, {one});
        EXPECT_TRUE(view.status_text().ends_with("Skipped observations: 2"));
    }
    show(view, 3s + skipped_display_time, {one});
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:08");
}
