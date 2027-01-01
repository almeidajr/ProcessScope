#include "capture_failure.h"
#include "collection.h"
#include "monitoring.h"
#include "monitoring_view.h"
#include "monitoring_view_test_support.h"
#include "scripted_monitoring.h"
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <expected>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

using namespace std::chrono_literals;

static constexpr auto recovery_display_time = 5s;

static auto failure_of(capture_failure native) -> std::expected<observed_snapshot, collection_failure>
{
    return std::unexpected(collection_failure{.native = native, .fallback = no_snapshot});
}

using optional_message = std::optional<std::pair<message_kind, std::string>>;

static auto message_of(const monitoring_view& view) -> optional_message
{
    return view.message().transform([](const auto& message) { return std::pair{message.kind, message.text}; });
}

// Empty if there is no message.
static auto message_text(const monitoring_view& view) -> std::string
{
    return message_of(view).value_or(std::pair{message_kind::degraded, ""}).second;
}

static constexpr auto degraded_text =
    "CPU Usage and memory are unavailable. Cause: NtQuerySystemInformation (NTSTATUS 0xffffffff)";

static constexpr auto recovered_text = "Monitoring has recovered.";

static constexpr auto missed_problem_text = "Some captures failed or were incomplete. Monitoring has recovered.";

// As when the window was busy during a problem.
static auto show_after_missed_problem(monitoring_view& view, std::chrono::seconds time) -> bool
{
    return view.observe(observation_at(time, {}), {.has_problem = true, .is_screen_reader_flag_set = false},
                        session_start + time);
}

TEST(monitoring_view, has_no_message_while_nothing_is_wrong)
{
    auto view = make_view();
    EXPECT_EQ(message_of(view), std::nullopt);
    EXPECT_FALSE(show(view, 0s, {process(1, "a", 1)}));
    EXPECT_EQ(message_of(view), std::nullopt);
}

TEST(monitoring_view, reports_a_degraded_capture_and_then_its_recovery)
{
    auto view = make_view();
    EXPECT_TRUE(show_degraded(view, 0s, {bare_process(1, "a")}));
    EXPECT_EQ(message_of(view), (optional_message{{message_kind::degraded, degraded_text}}));
    EXPECT_EQ(view.title(), "Degraded - ProcessScope");
    EXPECT_TRUE(show(view, 1s, {process(1, "a")}));
    EXPECT_EQ(message_of(view), (optional_message{{message_kind::recovered, recovered_text}}));
    EXPECT_EQ(view.title(), "ProcessScope");
}

TEST(monitoring_view, reports_a_failed_capture_with_both_causes_and_the_time_of_the_table)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1)});
    EXPECT_TRUE(show_failed(view, 1s));
    EXPECT_EQ(message_of(view),
              (optional_message{{message_kind::failed,
                                 "Could not read the process list. The table shows processes from 11:00:00. "
                                 "Causes: NtQuerySystemInformation (NTSTATUS 0xffffffff); "
                                 "CreateToolhelp32Snapshot failed (Windows error 5)"}}));
    EXPECT_EQ(view.title(), "Failed - ProcessScope");
}

TEST(monitoring_view, reports_a_failed_capture_before_there_is_anything_to_show)
{
    auto view = make_view();
    EXPECT_TRUE(show_failed(view, 0s));
    EXPECT_EQ(message_text(view), "Could not read the process list. There is nothing to show yet. "
                                  "Causes: NtQuerySystemInformation (NTSTATUS 0xffffffff); "
                                  "CreateToolhelp32Snapshot failed (Windows error 5)");
}

TEST(monitoring_view, reports_a_lasting_problem_once_and_a_changed_cause_again)
{
    auto view = make_view();
    constexpr native_failure other{.operation = native_operation::query, .status = -2};
    EXPECT_TRUE(show_outcome(view, 0s, failure_of(denied)));
    EXPECT_FALSE(show_outcome(view, 1s, failure_of(denied)));
    EXPECT_TRUE(show_outcome(view, 2s, failure_of(other)));
    EXPECT_TRUE(message_text(view).contains("(NTSTATUS 0xfffffffe)"));
    EXPECT_TRUE(show_degraded(view, 3s, {bare_process(1, "a")}));
    EXPECT_FALSE(show_degraded(view, 4s, {bare_process(1, "a")}));
    EXPECT_EQ(message_text(view), degraded_text);
}

TEST(monitoring_view, shows_a_recovery_until_the_first_observation_after_five_seconds)
{
    auto view = make_view();
    show_failed(view, 0s);
    show(view, 1s, {process(1, "a")});
    EXPECT_FALSE(show(view, recovery_display_time, {process(1, "a", 1)}));
    EXPECT_EQ(message_text(view), recovered_text);
    EXPECT_FALSE(show(view, 1s + recovery_display_time, {process(1, "a", 1)}));
    EXPECT_EQ(message_of(view), std::nullopt);
}

TEST(monitoring_view, reports_a_problem_that_came_and_went_unseen_as_one_recovery)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1)});
    EXPECT_TRUE(show_after_missed_problem(view, 3s));
    EXPECT_EQ(message_of(view), (optional_message{{message_kind::recovered, missed_problem_text}}));
    EXPECT_FALSE(show(view, 4s, {process(1, "a", 1)}));
    // Another one is reported too, for its own five seconds.
    constexpr auto second = 6s;
    EXPECT_TRUE(show_after_missed_problem(view, second));
    show(view, 3s + recovery_display_time, {process(1, "a", 1)});
    EXPECT_EQ(message_text(view), missed_problem_text);
    show(view, second + recovery_display_time, {process(1, "a", 1)});
    EXPECT_EQ(message_of(view), std::nullopt);
}

TEST(monitoring_view, reports_the_recovery_from_a_problem_on_display_even_if_another_one_was_missed)
{
    auto view = make_view();
    show_failed(view, 0s);
    EXPECT_TRUE(show_after_missed_problem(view, 3s));
    EXPECT_EQ(message_text(view), recovered_text);
}

TEST(monitoring_view, keeps_a_problem_through_a_pause_until_an_observation_confirms_or_clears_it)
{
    auto view = make_view();
    show_failed(view, 0s);
    const auto text = message_text(view);
    view.pause_or_resume(session_start);
    EXPECT_EQ(message_text(view), text);
    EXPECT_EQ(view.title(), "Paused - ProcessScope");
    view.pause_or_resume(session_start);
    EXPECT_EQ(message_text(view), text);
    EXPECT_EQ(view.title(), "Failed - ProcessScope");
    EXPECT_FALSE(show_failed(view, 0s));
    view.choose_interval(five_seconds);
    EXPECT_FALSE(show_failed(view, 0s));
    EXPECT_EQ(message_text(view), text);
    view.pause_or_resume(session_start);
    view.pause_or_resume(session_start);
    EXPECT_TRUE(show(view, 0s, {process(1, "a")}));
    EXPECT_EQ(message_text(view), recovered_text);
}

TEST(monitoring_view, removes_a_recovery_message_on_pausing)
{
    auto view = make_view();
    show_failed(view, 0s);
    show(view, 1s, {process(1, "a")});
    view.pause_or_resume(session_start + 1s);
    EXPECT_EQ(message_of(view), std::nullopt);
}

static constexpr auto stopped_text = "Monitoring has stopped because of an error. Resume to try again. "
                                     "The table shows processes from 11:00:00. Cause: bad allocation";

TEST(monitoring_view, reports_why_monitoring_stopped_until_the_user_resumes)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1)});
    view.stop("bad allocation");
    EXPECT_EQ(message_of(view), (optional_message{{message_kind::stopped, stopped_text}}));
    EXPECT_EQ(view.title(), "Stopped - ProcessScope");
    EXPECT_EQ(view.pause_command_text(), "Resume");
    EXPECT_EQ(cpu_usages(view), texts({"1.0%"}));
    EXPECT_EQ(view.pause_or_resume(session_start), session_change::start);
    EXPECT_EQ(message_of(view), std::nullopt);
    EXPECT_EQ(view.title(), "ProcessScope");
    EXPECT_EQ(view.pause_command_text(), "Pause");
    EXPECT_EQ(view.pause_or_resume(session_start), session_change::end);
}

TEST(monitoring_view, reports_a_stop_before_there_is_anything_to_show)
{
    auto view = make_view();
    view.stop("bad allocation");
    EXPECT_EQ(message_text(view),
              "Monitoring has stopped because of an error. Resume to try again. Cause: bad allocation");
    EXPECT_EQ(view.status_text(), "Stopped");
    view.pause_or_resume(session_start);
    EXPECT_EQ(view.status_text(), "Reading processes\u{2026}");
}

TEST(monitoring_view, only_stores_an_interval_chosen_after_monitoring_stopped)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1)});
    view.stop("bad allocation");
    EXPECT_EQ(view.choose_interval(five_seconds), session_change::none);
    EXPECT_EQ(view.interval_command_text(), "Interval: 5 seconds");
    EXPECT_EQ(message_text(view), stopped_text);
    EXPECT_EQ(view.title(), "Stopped - ProcessScope");
    EXPECT_EQ(view.pause_or_resume(session_start), session_change::start);
    EXPECT_EQ(interval_choices.at(view.chosen_interval()).length, 5s);
}

TEST(monitoring_view, replaces_a_problem_when_monitoring_stops_and_reports_it_again_if_it_lasts)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1)});
    show_failed(view, 1s);
    view.stop("bad allocation");
    EXPECT_EQ(message_text(view), stopped_text);
    EXPECT_EQ(view.title(), "Stopped - ProcessScope");
    view.pause_or_resume(session_start + 1s);
    EXPECT_EQ(message_of(view), std::nullopt);
    EXPECT_EQ(view.title(), "ProcessScope");
    EXPECT_TRUE(show_failed(view, 0s));
    EXPECT_EQ(view.title(), "Failed - ProcessScope");
}

TEST(monitoring_view, begins_again_after_monitoring_stopped)
{
    auto view = make_view();
    show(view, 4s, {process(1, "a", 1), process(2, "b", 2)});
    view.stop("bad allocation");
    view.pause_or_resume(session_start);
    expect_new_session(view);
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

TEST(monitoring_view, still_selects_and_sorts_after_a_failure)
{
    auto view = make_view();
    show(view, 0s, {process(1, "b", 2), process(2, "a", 1)});
    show_failed(view, move_interval);
    EXPECT_EQ(pids(view), texts({"1", "2"}));
    select(view, 0);
    sort_by(view, move_interval, table_column::name);
    EXPECT_EQ(pids(view), texts({"2", "1"}));
    EXPECT_EQ(position(view).first, 1U);
}
