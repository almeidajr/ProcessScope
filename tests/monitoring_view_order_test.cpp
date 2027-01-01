#include "monitoring_view.h"
#include "monitoring_view_test_support.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

using namespace std::chrono_literals;

TEST(monitoring_view, keeps_the_selection_and_focus_on_their_processes)
{
    auto view = make_view();
    EXPECT_EQ(position(view), nowhere);
    show(view, 0s, {process(1, "a", 3), process(2, "b", 2), process(3, "c", 1)});
    EXPECT_EQ(position(view), nowhere);
    view.set_position({.selected = 2, .focused = 1});
    show(view, 1s, {process(1, "a", 1), process(2, "b", 2), process(3, "c", 3)});
    EXPECT_EQ(position(view), (std::pair{optional_row{2}, optional_row{1}}));
    show(view, move_interval, {process(1, "a", 1), process(2, "b", 3), process(3, "c", 4)});
    EXPECT_EQ(position(view), (std::pair{optional_row{0}, optional_row{1}}));
    view.set_position({.selected = std::nullopt, .focused = std::nullopt});
    EXPECT_EQ(position(view), nowhere);
}

TEST(monitoring_view, clears_the_selection_when_its_row_leaves)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 3), process(2, "b", 2), process(3, "c", 1)});
    select(view, 1);
    show(view, 1s, {process(1, "a", 3), process(3, "c", 1)});
    EXPECT_EQ(position(view).first, 1U);
    show(view, move_interval, {process(1, "a", 3), process(3, "c", 1)});
    // The focus stays in place, so the arrow keys continue from there.
    EXPECT_EQ(position(view), (std::pair{optional_row{}, optional_row{1}}));
    show(view, move_interval + 1s, {process(1, "a", 3)});
    show(view, 2 * move_interval, {process(1, "a", 3)});
    EXPECT_EQ(position(view).second, 0U);
    show(view, (2 * move_interval) + 1s, {});
    show(view, 3 * move_interval, {});
    EXPECT_EQ(position(view), nowhere);
}

TEST(monitoring_view, keeps_the_selection_through_a_degraded_capture)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1), process(2, "b", 2)});
    select(view, 1);
    show_degraded(view, move_interval, {bare_process(2, "b"), bare_process(1, "a")});
    EXPECT_EQ(position(view).first, 1U);
    show(view, 2 * move_interval, {process(1, "a", 3), process(2, "b", 2)});
    EXPECT_EQ(pids(view), texts({"1", "2"}));
    EXPECT_EQ(position(view).first, 0U);
}

TEST(monitoring_view, checks_the_last_known_creation_time_after_recovery)
{
    auto view = make_view();
    auto reused = process(1, "a", 1);
    reused.row.creation_time = 2;
    show(view, 0s, {process(1, "a", 1)});
    select(view, 0);
    show_degraded(view, 1s, {bare_process(1, "a")});
    show_degraded(view, 2s, {bare_process(1, "a")});
    show(view, 3s, {reused});
    // The selected process has ended, and the one with its PID and name waits.
    EXPECT_EQ(cpu_usages(view), texts({""}));
    EXPECT_EQ(position(view).first, 0U);
    show(view, 3s + move_interval, {reused});
    EXPECT_EQ(cpu_usages(view), texts({"1.0%"}));
    EXPECT_EQ(position(view).first, std::nullopt);
}

TEST(monitoring_view, does_not_select_another_name_with_the_same_pid_in_a_degraded_capture)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1)});
    select(view, 0);
    show_degraded(view, 1s, {bare_process(1, "b")});
    EXPECT_EQ(names(view), texts({"a (ended)"}));
    EXPECT_EQ(position(view).first, 0U);
    show_degraded(view, move_interval, {bare_process(1, "b")});
    EXPECT_EQ(pids(view), texts({"1"}));
    EXPECT_EQ(position(view).first, std::nullopt);
}

TEST(monitoring_view, finds_a_process_by_the_start_of_its_name)
{
    auto view = make_view();
    show(view, 0s,
         {process(1, "Code.exe", 4), process(2, "cmd.exe", 3), process(3, "\u{e9}.exe", 2), process(4, "\t", 1)});
    EXPECT_EQ(view.find_name("c", 0), 0U);
    EXPECT_EQ(view.find_name("C", 1), 1U);
    EXPECT_EQ(view.find_name("c", 2), 0U);
    EXPECT_EQ(view.find_name("CO", 1), 0U);
    EXPECT_EQ(view.find_name("\u{e9}", 0), 2U);
    EXPECT_EQ(view.find_name("\t", 0), 3U);
    EXPECT_EQ(view.find_name("ode", 0), std::nullopt);
    EXPECT_EQ(view.find_name("cmd.exe.", 0), std::nullopt);
    EXPECT_EQ(make_view().find_name("c", 0), std::nullopt);
}

TEST(monitoring_view, orders_by_cpu_usage_with_unavailable_values_last)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a"), process(2, "b", 0), process(3, "c", 2), process(4, "d", 100.0)});
    EXPECT_EQ(pids(view), texts({"4", "3", "2", "1"}));
}

TEST(monitoring_view, treats_cpu_usages_that_look_equal_as_ties)
{
    auto view = make_view();
    constexpr double shown_as_two = 1.96;
    constexpr double tiny = 0.01;
    constexpr double larger_but_still_tiny = 0.09;
    show(view, 0s,
         {process(1, "b", 2), process(2, "a", shown_as_two), process(3, "b", larger_but_still_tiny),
          process(4, "a", tiny)});
    EXPECT_EQ(pids(view), texts({"2", "1", "4", "3"}));
    EXPECT_EQ(cpu_usages(view), texts({"2.0%", "2.0%", "<0.1%", "<0.1%"}));
}

TEST(monitoring_view, orders_ties_by_name_ignoring_the_case_of_a_to_z_and_then_by_pid)
{
    auto view = make_view();
    const auto processes = {process(8, "b", 1),      process(7, "B", 1),      process(6, "b", 1), process(5, "Z", 1),
                            process(4, "\u{e9}", 1), process(3, "\u{c9}", 1), process(2, "a", 1)};
    show(view, 0s, processes);
    EXPECT_EQ(pids(view), texts({"2", "6", "7", "8", "5", "3", "4"}));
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
    show_degraded(view, move_interval, {bare_process(4, "a"), bare_process(3, "c"), bare_process(1, "a")});
    EXPECT_EQ(pids(view), texts({"1", "2", "3", "4"}));
}

static auto with_memory(observed_process process, process_memory memory) -> observed_process
{
    process.row.memory = memory;
    return process;
}

TEST(monitoring_view, sorts_ascending_by_another_column_and_then_reverses)
{
    using enum table_column;
    auto view = make_view();
    const auto processes = {with_memory(process(10, "b", 3), {.working_set = 2 * mib, .private_bytes = 30 * mib}),
                            with_memory(process(9, "c", 1), {.working_set = 10 * mib, .private_bytes = 4 * mib}),
                            with_memory(process(11, "a", 2), {.working_set = 3 * mib, .private_bytes = 5 * mib})};
    show(view, 0s, processes);
    const auto expected = {std::pair{name, texts({"11", "10", "9"})}, std::pair{pid, texts({"9", "10", "11"})},
                           std::pair{cpu_usage, texts({"9", "11", "10"})},
                           std::pair{working_set, texts({"10", "11", "9"})},
                           std::pair{private_bytes, texts({"9", "11", "10"})}};
    for (auto [column, order] : expected)
    {
        sort_by(view, 1s, column);
        EXPECT_EQ(pids(view), order);
        sort_by(view, 1s, column);
        std::ranges::reverse(order);
        EXPECT_EQ(pids(view), order);
    }
}

TEST(monitoring_view, reverses_the_order_at_start_with_the_first_click_on_cpu)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1), process(2, "b", 2)});
    sort_by(view, 1s, table_column::cpu_usage);
    EXPECT_EQ(pids(view), texts({"1", "2"}));
}

TEST(monitoring_view, keeps_unavailable_values_last_in_both_directions)
{
    using enum table_column;
    const auto columns = {cpu_usage, working_set, private_bytes};
    for (const auto column : columns)
    {
        auto view = make_view();
        show(view, 0s, {bare_process(2, "b"), process(3, "c", 1), bare_process(1, "a")});
        sort_by(view, 0s, column);
        EXPECT_EQ(pids(view), texts({"3", "1", "2"}));
        sort_by(view, 0s, column);
        EXPECT_EQ(pids(view), texts({"3", "1", "2"}));
    }
}

TEST(monitoring_view, orders_ties_the_same_in_both_directions_of_every_column)
{
    using enum table_column;
    // The memory of the first process is larger, but looks equal.
    const auto processes = {with_memory(process(3, "b", 1), {.working_set = mib + 1, .private_bytes = (2 * mib) + 1}),
                            process(2, "B", 1), process(1, "b", 1)};
    const auto columns = {name, cpu_usage, working_set, private_bytes};
    for (const auto column : columns)
    {
        auto view = make_view();
        show(view, 0s, processes);
        sort_by(view, 0s, column);
        EXPECT_EQ(pids(view), texts({"1", "2", "3"}));
        sort_by(view, 0s, column);
        EXPECT_EQ(pids(view), texts({"1", "2", "3"}));
    }
}

TEST(monitoring_view, sorts_by_name_and_pid_when_the_chosen_column_has_no_values)
{
    auto view = make_view();
    show(view, 0s, {process(3, "b"), process(2, "b"), process(4, "a")});
    sort_by(view, 0s, table_column::cpu_usage);
    EXPECT_EQ(pids(view), texts({"4", "2", "3"}));
    // Sorts by the chosen column as soon as it has values.
    show(view, 1s, {process(3, "b", 1), process(2, "b", 2), process(4, "a", 3)});
    EXPECT_EQ(pids(view), texts({"3", "2", "4"}));
}

TEST(monitoring_view, sorts_by_a_column_without_values_after_the_table_was_sorted)
{
    auto view = make_view();
    show(view, 0s, {process(1, "c", 3), process(2, "b", 2), process(3, "a", 1)});
    show_degraded(view, 1s, {bare_process(1, "c"), bare_process(2, "b"), bare_process(3, "a")});
    sort_by(view, 1s, table_column::working_set);
    EXPECT_EQ(pids(view), texts({"3", "2", "1"}));
}

TEST(monitoring_view, sorts_the_first_observation_by_a_column_chosen_before_it)
{
    auto view = make_view();
    sort_by(view, 0s, table_column::name);
    view.move_rows(session_start);
    show(view, 1s, {process(1, "b"), process(2, "a")});
    EXPECT_EQ(pids(view), texts({"2", "1"}));
}

TEST(monitoring_view, names_the_table_with_its_sorting)
{
    auto view = make_view();
    EXPECT_EQ(view.table_name(), "Processes, sorted by CPU, descending");
    sort_by(view, 0s, table_column::working_set);
    EXPECT_EQ(view.table_name(), "Processes, sorted by Working Set (MiB), ascending");
    sort_by(view, 0s, table_column::working_set);
    EXPECT_EQ(view.table_name(), "Processes, sorted by Working Set (MiB), descending");
}

TEST(monitoring_view, holds_the_rows_until_three_seconds_after_the_last_input)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 2), process(2, "b", 1)});
    view.hold_rows(session_start + 3s);
    view.hold_rows(session_start + 4s);
    const auto held = {move_interval, 6s};
    for (const auto time : held)
    {
        show(view, time, {process(1, "a", 1), process(3, "c", 3)});
        EXPECT_EQ(pids(view), texts({"1", "2"}));
        EXPECT_EQ(cpu_usages(view), texts({"1.0%", ""}));
    }
    show(view, 4s + hold_time, {process(1, "a", 1), process(3, "c", 3)});
    EXPECT_EQ(pids(view), texts({"3", "1", "2"}));
}

TEST(monitoring_view, holds_the_rows_from_opening_the_menu_until_three_seconds_after_it_closes)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 2), process(2, "b", 1)});
    select(view, 1);
    view.set_menu_open(true, session_start + 1s);
    constexpr auto closing_time = 60s;
    for (const auto time : {move_interval, closing_time})
    {
        show(view, time, {process(1, "a", 1), process(3, "c", 3)});
        EXPECT_EQ(names(view), texts({"a", "b (ended)"}));
        EXPECT_EQ(cpu_usages(view), texts({"1.0%", ""}));
    }
    view.set_menu_open(false, session_start + closing_time);
    EXPECT_EQ(view.copied_text(), "b (ended)\t2\t\t\t");
    show(view, closing_time + hold_time - 1s, {process(1, "a", 1), process(3, "c", 3)});
    EXPECT_EQ(pids(view), texts({"1", "2"}));
    show(view, closing_time + hold_time, {process(1, "a", 1), process(3, "c", 3)});
    EXPECT_EQ(pids(view), texts({"3", "1"}));
}

TEST(monitoring_view, copies_the_selected_row_as_shown)
{
    auto view = make_view();
    EXPECT_EQ(view.copied_text(), std::nullopt);
    show(view, 0s, {process(1, "a", 2), process(2, "b\t", 1)});
    EXPECT_EQ(view.copied_text(), std::nullopt);
    view.set_position({.selected = 1, .focused = 0});
    EXPECT_EQ(view.copied_text(), "b\\u0009\t2\t1.0%\t1.0\t2.0");
}

TEST(monitoring_view, fills_the_table_but_does_not_sort_it_while_it_is_in_use)
{
    auto view = make_view();
    view.hold_rows(session_start);
    show(view, 0s, {process(1, "a"), process(2, "b")});
    EXPECT_EQ(pids(view), texts({"1", "2"}));
    show(view, 1s, {process(1, "a", 1), process(2, "b", 2)});
    EXPECT_EQ(pids(view), texts({"1", "2"}));
    show(view, hold_time, {process(1, "a", 1), process(2, "b", 2)});
    EXPECT_EQ(pids(view), texts({"2", "1"}));
}

TEST(monitoring_view, says_in_the_status_line_that_the_order_is_held)
{
    auto view = make_view();
    view.hold_rows(session_start);
    EXPECT_EQ(view.status_text(), "Reading processes\u{2026}");
    show(view, 2s, {process(1, "a", 1)});
    EXPECT_EQ(view.status_text(),
              "Processes: 1  \u{2022}  Updated: 11:00:02  \u{2022}  Order held while you use the table"
              "  \u{2022}  Skipped observations: 2");
    show_failed(view, hold_time);
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:02  \u{2022}  Skipped observations: 2");
}

TEST(monitoring_view, updates_the_row_order_at_once_while_the_table_is_in_use)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 3), process(2, "b", 2)});
    view.hold_rows(session_start + 1s);
    show(view, 1s, {process(1, "a", 3), process(3, "c", 4)});
    view.move_rows(session_start + 1s);
    EXPECT_EQ(pids(view), texts({"3", "1", "2"}));
    // The next move is due five seconds later.
    const auto changed = {process(1, "a", 5), process(3, "c", 4)};
    show(view, move_interval, changed);
    EXPECT_EQ(pids(view), texts({"3", "1", "2"}));
    show(view, move_interval + 1s, changed);
    EXPECT_EQ(pids(view), texts({"1", "3"}));
}

TEST(monitoring_view, updates_the_rows_but_not_their_order_without_values_to_sort_by)
{
    auto view = make_view();
    show(view, 0s, {process(3, "c", 1), process(2, "b", 2), process(1, "a", 3)});
    show_degraded(view, 1s, {bare_process(4, "a"), bare_process(3, "c"), bare_process(1, "a")});
    view.move_rows(session_start + 1s);
    EXPECT_EQ(pids(view), texts({"1", "2", "3", "4"}));
}

TEST(monitoring_view, keeps_the_rows_still_while_the_screen_reader_flag_is_set)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 3), process(2, "b", 2)});
    const auto changed = {process(1, "a", 1), process(3, "c", 4)};
    const auto times = {move_interval, 2 * move_interval};
    for (const auto time : times)
    {
        show_with_screen_reader_flag(view, time, changed);
        EXPECT_EQ(names(view), texts({"a", "b (ended)"}));
        EXPECT_EQ(cpu_usages(view), texts({"1.0%", ""}));
        EXPECT_TRUE(view.status_text().contains("New processes waiting: 1"));
    }
    show(view, (2 * move_interval) + 1s, changed);
    EXPECT_EQ(names(view), texts({"c (new)", "a"}));
}

TEST(monitoring_view, keeps_the_rows_still_while_narrator_runs)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 2), process(2, "b", 1)});
    show(view, move_interval, {process(1, "a", 1), process(2, "b", 2), process(3, "NARRATOR.exe", 0)});
    EXPECT_EQ(names(view), texts({"a", "b"}));
    show_degraded(view, move_interval + 1s, {bare_process(1, "a"), bare_process(3, "Narrator.exe")});
    EXPECT_EQ(names(view), texts({"a", "b (ended)"}));
    show(view, move_interval + 2s, {process(1, "a", 1), process(4, "Narrator.exe.exe", 2)});
    EXPECT_EQ(names(view), texts({"Narrator.exe.exe (new)", "a", "b (ended)"}));
}

TEST(monitoring_view, fills_and_sorts_the_table_once_while_a_screen_reader_runs)
{
    auto view = make_view();
    show_with_screen_reader_flag(view, 0s, {process(1, "a"), process(2, "b")});
    EXPECT_EQ(names(view), texts({"a", "b"}));
    show_with_screen_reader_flag(view, 1s, {process(1, "a", 1), process(2, "b", 2)});
    EXPECT_EQ(names(view), texts({"b", "a"}));
    show_with_screen_reader_flag(view, 1s + move_interval, {process(1, "a", 2), process(2, "b", 1)});
    EXPECT_EQ(names(view), texts({"b", "a"}));
}

TEST(monitoring_view, moves_the_rows_for_the_user_while_a_screen_reader_runs)
{
    const auto update_order = [](monitoring_view& view) { view.move_rows(session_start + 1s + mark_time); };
    const auto sort = [](monitoring_view& view) {
        view.sort_by(table_column::cpu_usage, session_start + 1s + mark_time);
        view.sort_by(table_column::cpu_usage, session_start + 1s + mark_time);
    };
    const std::initializer_list<void (*)(monitoring_view&)> commands = {update_order, sort};
    for (const auto move : commands)
    {
        auto view = make_view();
        show(view, 0s, {process(1, "a", 3), process(2, "b", 2)});
        show_with_screen_reader_flag(view, 1s, {process(1, "a", 3), process(3, "c", 4)});
        show_with_screen_reader_flag(view, 1s + mark_time, {process(1, "a", 3), process(3, "c", 4)});
        move(view);
        EXPECT_EQ(names(view), texts({"c (new)", "a"}));
    }
}
