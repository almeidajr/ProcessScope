#include "monitoring_view.h"
#include "monitoring_view_test_support.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

static auto filter(monitoring_view& view, std::chrono::seconds time, std::string_view text)
    -> std::optional<std::string>
{
    return view.filter_by(text, session_start + time);
}

TEST(monitoring_view, shows_the_processes_whose_name_contains_the_filter_or_whose_pid_starts_with_it)
{
    constexpr std::uint32_t pid = 32;
    constexpr std::uint32_t longer_pid = 320;
    constexpr std::uint32_t pid_with_it_inside = 132;
    auto view = make_view();
    show(view, 0s,
         {process(pid, "svcHost.exe"), process(pid_with_it_inside, "my host"), process(longer_pid, "\u{c9}T\u{c9}.exe"),
          process(4, "a\tb")});
    using filter_and_pids = std::pair<std::string_view, std::vector<std::string>>;
    for (const auto& [text, expected] :
         {filter_and_pids{"HOST", texts({"132", "32"})}, filter_and_pids{"32", texts({"32", "320"})},
          filter_and_pids{"132", texts({"132"})}, filter_and_pids{"  y h ", texts({"132"})}, filter_and_pids{"yh", {}},
          filter_and_pids{"\u{c9}t", texts({"320"})}, filter_and_pids{"\u{e9}t", {}},
          filter_and_pids{"\t", texts({"4"})}, filter_and_pids{"u0009", {}},
          filter_and_pids{"  ", texts({"4", "132", "32", "320"})},
          filter_and_pids{"", texts({"4", "132", "32", "320"})}})
    {
        filter(view, 0s, text);
        EXPECT_EQ(pids(view), expected) << text;
    }
}

TEST(monitoring_view, does_not_match_the_filter_with_a_mark)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 1)});
    show(view, move_interval, {process(1, "a", 2), process(2, "b", 1), process(3, "renew", 0)});
    EXPECT_EQ(names(view), texts({"a", "b (new)", "renew (new)"}));
    filter(view, move_interval, "new");
    EXPECT_EQ(names(view), texts({"renew (new)"}));
}

TEST(monitoring_view, applies_a_filter_at_once_like_an_update_of_the_row_order)
{
    using preparation = void (*)(monitoring_view&);
    constexpr auto change_time = 1s + mark_time;
    const std::initializer_list<preparation> preparations = {
        [](monitoring_view& view) { view.hold_rows(session_start + 1s + mark_time); },
        [](monitoring_view& view) { view.pause_or_resume(session_start + 1s + mark_time); },
        [](monitoring_view& view) { view.stop("Out of memory"); },
        [](monitoring_view&) { /* Only a screen reader. */ }};
    for (const auto prepare : preparations)
    {
        auto view = make_view();
        show(view, 0s, {process(1, "ax", 3), process(2, "bx", 2), process(3, "c", 1)});
        const auto changed = {process(1, "ax", 3), process(3, "c", 1), process(4, "dx", 4)};
        show_with_screen_reader_flag(view, 1s, changed);
        show_with_screen_reader_flag(view, change_time, changed);
        prepare(view);
        filter(view, change_time, "x");
        EXPECT_EQ(names(view), texts({"dx (new)", "ax"}));
        filter(view, change_time, "");
        EXPECT_EQ(names(view), texts({"dx (new)", "ax", "c"}));
    }
}

TEST(monitoring_view, does_nothing_for_the_same_filter)
{
    auto view = make_view();
    show(view, 0s, {process(1, "ax", 2), process(2, "bx", 1)});
    filter(view, 0s, "x");
    show(view, 1s, {process(1, "ax", 1), process(2, "bx", 2), process(3, "cx", 3)});
    filter(view, 1s, " x ");
    EXPECT_EQ(names(view), texts({"ax", "bx"}));
    // The next move is still due five seconds after the first filter.
    show(view, move_interval, {process(1, "ax", 1), process(2, "bx", 2), process(3, "cx", 3)});
    EXPECT_EQ(names(view), texts({"cx (new)", "bx", "ax"}));
}

TEST(monitoring_view, adds_and_removes_matching_rows_by_the_usual_rules)
{
    auto view = make_view();
    show(view, 0s, {process(1, "ax", 3), process(2, "bx", 2), process(3, "c", 1)});
    filter(view, 0s, "x");
    const auto changed = {process(1, "ax", 3), process(4, "dx", 4), process(0, "e", 4)};
    show(view, 1s, changed);
    EXPECT_EQ(names(view), texts({"ax", "bx (ended)"}));
    EXPECT_TRUE(view.status_text().ends_with("New processes waiting: 1"));
    show(view, move_interval, changed);
    EXPECT_EQ(names(view), texts({"dx (new)", "ax"}));
}

TEST(monitoring_view, keeps_hidden_rows_up_to_date)
{
    auto view = make_view();
    show(view, 0s, {process(1, "ax", 1), process(2, "b", 3), process(3, "c", 2)});
    filter(view, 0s, "x");
    show(view, 1s, {process(1, "ax", 1), process(2, "b", 3)});
    show(view, 2s, {process(1, "ax", 1), process(2, "b", 2), process(4, "d", 4)});
    filter(view, 2s, "");
    EXPECT_EQ(names(view), texts({"d (new)", "b", "ax", "c (ended)"}));
    EXPECT_EQ(cpu_usages(view), texts({"4.0%", "2.0%", "1.0%", ""}));
    filter(view, 2s, "x");
    show(view, 1s + mark_time, {process(1, "ax", 1), process(2, "b", 2), process(4, "d", 4)});
    filter(view, 1s + mark_time, "");
    EXPECT_EQ(names(view), texts({"d (new)", "b", "ax"}));
}

TEST(monitoring_view, sorts_the_matching_rows_by_each_column)
{
    auto view = make_view();
    auto large = process(2, "bx", 1);
    large.row.memory = process_memory{.working_set = 3 * mib, .private_bytes = 3 * mib};
    show(view, 0s, {process(1, "ax", 2), large, process(3, "c", 3)});
    filter(view, 0s, "x");
    EXPECT_EQ(names(view), texts({"ax", "bx"}));
    using enum table_column;
    const auto columns = {name, pid, working_set, private_bytes};
    for (const auto column : columns)
    {
        view.sort_by(column, session_start);
        EXPECT_EQ(names(view), texts({"ax", "bx"}));
        view.sort_by(column, session_start);
        EXPECT_EQ(names(view), texts({"bx", "ax"}));
    }
    view.sort_by(cpu_usage, session_start);
    EXPECT_EQ(names(view), texts({"bx", "ax"}));
}

TEST(monitoring_view, sorts_the_matching_rows_when_only_hidden_ones_have_values)
{
    auto view = make_view();
    show(view, 0s, {process(1, "bx", 2), process(2, "ax", 1), process(3, "c", 3)});
    filter(view, 0s, "x");
    show(view, 1s, {process(1, "bx"), process(2, "ax"), process(3, "c", 3)});
    view.move_rows(session_start + 1s);
    EXPECT_EQ(names(view), texts({"ax", "bx"}));
}

TEST(monitoring_view, keeps_the_order_of_all_rows_through_a_filter_without_values_to_sort_by)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 3), process(2, "bx", 2), process(3, "c", 1)});
    show_degraded(view, 1s, {bare_process(1, "a"), bare_process(2, "bx"), bare_process(3, "c")});
    filter(view, 1s, "x");
    EXPECT_EQ(pids(view), texts({"2"}));
    filter(view, 1s, "");
    EXPECT_EQ(pids(view), texts({"1", "2", "3"}));
}

TEST(monitoring_view, keeps_the_selection_of_a_match_through_a_filter)
{
    auto view = make_view();
    show(view, 0s, {process(1, "a", 3), process(2, "bx", 2), process(3, "cxy", 1)});
    select(view, 2);
    filter(view, 0s, "x");
    EXPECT_EQ(position(view), (std::pair{optional_row{1}, optional_row{1}}));
    filter(view, 0s, "xy");
    EXPECT_EQ(position(view), (std::pair{optional_row{0}, optional_row{0}}));
    EXPECT_EQ(view.copied_text(), "cxy\t3\t1.0%\t1.0\t2.0");
    filter(view, 0s, "");
    EXPECT_EQ(position(view), (std::pair{optional_row{2}, optional_row{2}}));
}

TEST(monitoring_view, clears_the_selection_and_moves_the_focus_when_the_filter_hides_their_row)
{
    auto view = make_view();
    show(view, 0s, {process(1, "ax", 4), process(2, "b", 3), process(3, "cx", 2), process(4, "d", 1)});
    select(view, 1);
    filter(view, 0s, "x");
    EXPECT_EQ(position(view), (std::pair{optional_row{}, optional_row{1}}));
    EXPECT_EQ(view.copied_text(), std::nullopt);
    filter(view, 0s, "");
    EXPECT_EQ(position(view), (std::pair{optional_row{}, optional_row{2}}));
    select(view, 3);
    filter(view, 0s, "ax");
    EXPECT_EQ(position(view), (std::pair{optional_row{}, optional_row{0}}));
    filter(view, 0s, "nothing");
    EXPECT_EQ(position(view), nowhere);
    filter(view, 0s, "");
    EXPECT_EQ(position(view), nowhere);
}

TEST(monitoring_view, finds_a_typed_name_only_in_the_matching_rows)
{
    auto view = make_view();
    show(view, 0s, {process(1, "code", 4), process(2, "cmd.exe", 3), process(3, "d.exe", 2)});
    filter(view, 0s, "exe");
    EXPECT_EQ(view.find_name("c", 0), 0U);
    EXPECT_EQ(view.find_name("co", 0), std::nullopt);
    EXPECT_EQ(view.find_name("d", 0), 1U);
}

TEST(monitoring_view, counts_the_matching_processes_of_the_last_snapshot)
{
    auto view = make_view();
    filter(view, 0s, "x");
    EXPECT_EQ(view.status_text(), "Reading processes\u{2026}");
    show(view, 0s, {process(1, "ax", 1), process(2, "bx", 1), process(3, "c", 1)});
    EXPECT_EQ(names(view), texts({"ax", "bx"}));
    EXPECT_EQ(view.status_text(), "Processes: 2 of 3  \u{2022}  Updated: 11:00:00");
    // The ended one does not count, and the waiting one does.
    show(view, 1s, {process(1, "ax", 1), process(3, "c", 1), process(4, "dx", 1), process(0, "e", 1)});
    EXPECT_EQ(view.status_text(), "Processes: 2 of 4  \u{2022}  Updated: 11:00:01  \u{2022}  New processes waiting: 1");
    filter(view, 1s, "nothing");
    EXPECT_TRUE(view.rows().empty());
    EXPECT_EQ(view.status_text(), "Processes: 0 of 4  \u{2022}  Updated: 11:00:01");
    show(view, 2s, {process(1, "ax", 1), process(3, "c", 1)});
    EXPECT_EQ(view.status_text(), "Processes: 0 of 2  \u{2022}  Updated: 11:00:02");
    filter(view, 2s, " ");
    EXPECT_EQ(view.status_text(), "Processes: 2  \u{2022}  Updated: 11:00:02");
}

TEST(monitoring_view, announces_the_number_of_matches_after_each_change_of_the_filter)
{
    auto view = make_view();
    show(view, 0s, {process(1, "ax", 1), process(2, "bx", 1), process(3, "c", 1)});
    EXPECT_EQ(filter(view, 0s, "x"), "2 of 3 processes");
    EXPECT_EQ(filter(view, 0s, " x "), std::nullopt);
    // One match has ended and two are waiting.
    show(view, 1s, {process(1, "ax", 1), process(3, "c", 1), process(4, "dx", 1), process(0, "ex", 1)});
    EXPECT_EQ(filter(view, 1s, "X"), "3 of 4 processes");
    view.pause_or_resume(session_start + 1s);
    EXPECT_EQ(filter(view, 1s, "nothing"), "0 of 4 processes");
    EXPECT_EQ(filter(view, 1s, " "), "4 processes");
    EXPECT_EQ(filter(view, 1s, ""), std::nullopt);
}

TEST(monitoring_view, announces_no_number_of_matches_before_the_first_snapshot)
{
    auto view = make_view();
    EXPECT_EQ(filter(view, 0s, "x"), std::nullopt);
    show_failed(view, 0s);
    EXPECT_EQ(filter(view, 0s, ""), std::nullopt);
}

TEST(monitoring_view, names_the_table_with_its_filter)
{
    auto view = make_view();
    filter(view, 0s, " Chrome ");
    EXPECT_EQ(view.table_name(), "Processes filtered by \"Chrome\", sorted by CPU, descending");
    filter(view, 0s, " ");
    EXPECT_EQ(view.table_name(), "Processes, sorted by CPU, descending");
}

TEST(monitoring_view, keeps_the_filter_through_sessions_and_errors)
{
    auto view = make_view();
    filter(view, 0s, "x");
    show(view, 0s, {process(1, "ax", 1), process(2, "b", 1)});
    view.pause_or_resume(session_start);
    view.pause_or_resume(session_start);
    view.choose_interval(0);
    show_failed(view, 0s);
    view.stop("Out of memory");
    view.pause_or_resume(session_start + 1s);
    show(view, move_interval, {process(1, "ax", 1), process(2, "b", 1), process(3, "cx", 1), process(4, "d", 1)});
    EXPECT_EQ(names(view), texts({"ax", "cx (new)"}));
}
