#include "monitoring_view.h"
#include "monitoring_view_test_support.h"
#include "scripted_monitoring.h"
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <string>

using namespace std::chrono_literals;

// Indexes of interval_choices.
static constexpr std::size_t half_second = 0;
static constexpr std::size_t one_second = 1;

TEST(monitoring_view, pauses_and_resumes_with_a_new_session)
{
    auto view = make_view();
    EXPECT_EQ(view.title(), "ProcessScope");
    EXPECT_EQ(view.pause_command_text(), "Pause");
    show(view, 0s, {process(1, "a", 1)});
    EXPECT_EQ(view.pause_or_resume(session_start), session_change::end);
    EXPECT_EQ(view.title(), "Paused - ProcessScope");
    EXPECT_EQ(view.pause_command_text(), "Resume");
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:00  \u{2022}  Paused");
    EXPECT_EQ(cpu_usages(view), texts({"1.0%"}));
    EXPECT_EQ(view.pause_or_resume(session_start), session_change::start);
    EXPECT_EQ(view.title(), "ProcessScope");
    EXPECT_EQ(view.pause_command_text(), "Pause");
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:00");
}

TEST(monitoring_view, can_pause_before_the_first_observation)
{
    auto view = make_view();
    view.pause_or_resume(session_start);
    EXPECT_EQ(view.status_text(), "Paused");
    view.pause_or_resume(session_start);
    EXPECT_EQ(view.status_text(), "Reading processes\u{2026}");
}

TEST(monitoring_view, starts_a_session_only_for_another_interval_while_running)
{
    auto view = make_view();
    EXPECT_EQ(view.interval_command_text(), "Interval: 1 second");
    EXPECT_EQ(view.choose_interval(one_second), session_change::none);
    EXPECT_EQ(view.choose_interval(half_second), session_change::start);
    EXPECT_EQ(view.interval_command_text(), "Interval: 0.5 seconds");
    view.pause_or_resume(session_start);
    EXPECT_EQ(view.choose_interval(five_seconds), session_change::none);
    EXPECT_EQ(view.interval_command_text(), "Interval: 5 seconds");
    EXPECT_EQ(view.pause_command_text(), "Resume");
    EXPECT_EQ(view.pause_or_resume(session_start), session_change::start);
    EXPECT_EQ(interval_choices.at(view.chosen_interval()).length, 5s);
}

// The first observations of a new session, after rows were already sorted by CPU Usage.
static void expect_new_session(monitoring_view& view)
{
    EXPECT_FALSE(view.status_text().contains("Skipped"));
    show(view, 0s, {process(1, "a"), process(2, "b")});
    EXPECT_EQ(cpu_usages(view), texts({"N/A", "N/A"}));
    EXPECT_EQ(pids(view), texts({"2", "1"}));
    EXPECT_EQ(view.status_text(),
              "Processes: 2  \u{2022}  Updated: 11:00:00  \u{2022}  CPU Usage appears after the next observation");
    show(view, 2s, {process(1, "a", 1), process(2, "b", 2)});
    EXPECT_EQ(cpu_usages(view), texts({"2.0%", "1.0%"}));
    EXPECT_EQ(view.status_text(), "Processes: 2  \u{2022}  Updated: 11:00:02  \u{2022}  Skipped observations: 1");
}

TEST(monitoring_view, begins_again_with_each_session)
{
    auto view = make_view();
    show(view, 4s, {process(1, "a", 1), process(2, "b", 2)});
    EXPECT_TRUE(view.status_text().ends_with("Skipped observations: 4"));
    view.choose_interval(five_seconds);
    expect_new_session(view);
    view.pause_or_resume(session_start);
    view.pause_or_resume(session_start);
    expect_new_session(view);
}

TEST(monitoring_view, does_not_announce_cpu_usage_after_the_session_ended)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a")});
    view.pause_or_resume(session_start);
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:00  \u{2022}  Paused");
    view.pause_or_resume(session_start);
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:00");
}

TEST(monitoring_view, reports_held_rows_only_while_running)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1)});
    view.hold_rows(session_start);
    view.pause_or_resume(session_start);
    view.hold_rows(session_start + 1s);
    EXPECT_FALSE(view.status_text().contains("Order held"));
    view.pause_or_resume(session_start + 2s);
    EXPECT_TRUE(view.status_text().ends_with("Order held while you use the table"));
    view.pause_or_resume(session_start + 2s);
    view.hold_rows(session_start + 2s);
    EXPECT_FALSE(view.status_text().contains("Order held"));
    view.pause_or_resume(session_start + 2s + hold_time);
    EXPECT_FALSE(view.status_text().contains("Order held"));
}

TEST(monitoring_view, sorts_and_updates_the_row_order_while_paused)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1), process(2, "b", 2)});
    show(view, 1s, {process(1, "a", 2), process(2, "b", 1), process(3, "c", 3)});
    view.pause_or_resume(session_start + 1s);
    EXPECT_EQ(pids(view), texts({"2", "1"}));
    view.move_rows(session_start + 1s);
    EXPECT_EQ(pids(view), texts({"3", "1", "2"}));
    view.sort_by(table_column::name, session_start + 1s);
    EXPECT_EQ(pids(view), texts({"1", "2", "3"}));
}

TEST(monitoring_view, begins_again_after_monitoring_stopped)
{
    auto view = make_view();
    show(view, 4s, {process(1, "a", 1), process(2, "b", 2)});
    view.stop("bad allocation");
    view.pause_or_resume(session_start);
    expect_new_session(view);
}
