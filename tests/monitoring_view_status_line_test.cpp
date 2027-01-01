#include "monitoring_view.h"
#include "monitoring_view_test_support.h"
#include "scripted_monitoring.h"
#include <gtest/gtest.h>

#include <chrono>
#include <initializer_list>
#include <string>

using namespace std::chrono_literals;

static constexpr auto skipped_display_time = 5s;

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

TEST(monitoring_view, promises_nothing_in_the_status_line_after_monitoring_stopped)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a")});
    view.hold_rows(session_start);
    view.stop("bad allocation");
    view.hold_rows(session_start + hold_time);
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:00");
}

TEST(monitoring_view, promises_no_cpu_usage_after_a_failure)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a")});
    show_failed(view, 1s);
    EXPECT_EQ(view.status_text(), "Processes: 1  \u{2022}  Updated: 11:00:00");
}
