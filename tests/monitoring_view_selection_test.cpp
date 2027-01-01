#include "monitoring_view.h"
#include "monitoring_view_test_support.h"
#include <gtest/gtest.h>

#include <chrono>
#include <optional>
#include <string>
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

TEST(monitoring_view, copies_the_selected_row_as_shown)
{
    auto view = make_view();
    EXPECT_EQ(view.copied_text(), std::nullopt);
    show(view, 0s, {process(1, "a", 2), process(2, "b\t", 1)});
    EXPECT_EQ(view.copied_text(), std::nullopt);
    view.set_position({.selected = 1, .focused = 0});
    EXPECT_EQ(view.copied_text(), "b\\u0009\t2\t1.0%\t1.0\t2.0");
}
