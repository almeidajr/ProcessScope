#include "capture_failure.h"
#include "collection.h"
#include "monitoring.h"
#include "monitoring_view.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

static constexpr std::uint64_t mib = 1048576;
static constexpr auto move_interval = 5s;
static constexpr auto skipped_display_time = 5s;
static constexpr auto hold_time = 3s;
static constexpr auto mark_time = 3s;
static constexpr auto recovery_display_time = 5s;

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
static auto observation_at(std::chrono::seconds time, std::expected<observed_snapshot, collection_failure> outcome)
    -> monitoring_observation
{
    return {.number = static_cast<std::uint64_t>(time.count()) + 1,
            .completed_at = session_wall_start + time,
            .since_previous = std::nullopt,
            .outcome = std::move(outcome)};
}

// Returns whether there is a new message.
static auto show_outcome(monitoring_view& view, std::chrono::seconds time,
                         std::expected<observed_snapshot, collection_failure> outcome) -> bool
{
    const bool has_problem = !outcome || outcome->cause.has_value();
    return view.observe(observation_at(time, std::move(outcome)),
                        {.has_problem = has_problem, .is_screen_reader_flag_set = false}, session_start + time);
}

static auto show(monitoring_view& view, std::chrono::seconds time, std::initializer_list<observed_process> processes)
    -> bool
{
    return show_outcome(view, time, observed_snapshot{.processes = vector_of(processes), .cause = std::nullopt});
}

static auto show_degraded(monitoring_view& view, std::chrono::seconds time,
                          std::initializer_list<observed_process> processes) -> bool
{
    return show_outcome(view, time, observed_snapshot{.processes = vector_of(processes), .cause = denied});
}

static auto show_failed(monitoring_view& view, std::chrono::seconds time) -> bool
{
    return show_outcome(view, time, std::unexpected(both_failed));
}

static auto column(const monitoring_view& view, table_column shown) -> std::vector<std::string>
{
    std::vector<std::string> cells;
    std::ranges::transform(view.rows(), std::back_inserter(cells),
                           [shown](const auto& row) { return row.cells.at(std::to_underlying(shown)); }, {});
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

static auto names(const monitoring_view& view) -> std::vector<std::string>
{
    return column(view, table_column::name);
}

static auto texts(std::initializer_list<std::string> values) -> std::vector<std::string>
{
    return vector_of(values);
}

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

static void select(monitoring_view& view, std::size_t row)
{
    view.set_position({.selected = row, .focused = row});
}

using optional_row = std::optional<std::size_t>;

// The selected and the focused row.
static auto position(const monitoring_view& view) -> std::pair<optional_row, optional_row>
{
    const auto [selected, focused] = view.position();
    return {selected, focused};
}

static constexpr std::pair<optional_row, optional_row> nowhere;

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

static void sort_by(monitoring_view& view, std::chrono::seconds time, table_column column)
{
    view.sort_by(column, session_start + time);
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

static void show_with_screen_reader_flag(monitoring_view& view, std::chrono::seconds time,
                                         std::initializer_list<observed_process> processes)
{
    view.observe(observation_at(time, observed_snapshot{.processes = vector_of(processes), .cause = std::nullopt}),
                 {.has_problem = false, .is_screen_reader_flag_set = true}, session_start + time);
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

// Indexes of interval_choices.
static constexpr std::size_t half_second = 0;
static constexpr std::size_t one_second = 1;
static constexpr std::size_t five_seconds = 3;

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

// Returns what to announce.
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
