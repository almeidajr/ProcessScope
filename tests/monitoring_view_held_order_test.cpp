#include "monitoring_view.h"
#include "monitoring_view_test_support.h"
#include "scripted_monitoring.h"
#include <gtest/gtest.h>

#include <chrono>
#include <initializer_list>
#include <string>

using namespace std::chrono_literals;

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
