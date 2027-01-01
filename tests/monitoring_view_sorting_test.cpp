#include "monitoring_view.h"
#include "monitoring_view_test_support.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <initializer_list>
#include <string>
#include <utility>

using namespace std::chrono_literals;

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

TEST(monitoring_view, updates_the_rows_but_not_their_order_without_values_to_sort_by)
{
    auto view = make_view();
    show(view, 0s, {process(3, "c", 1), process(2, "b", 2), process(1, "a", 3)});
    show_degraded(view, 1s, {bare_process(4, "a"), bare_process(3, "c"), bare_process(1, "a")});
    view.move_rows(session_start + 1s);
    EXPECT_EQ(pids(view), texts({"1", "2", "3", "4"}));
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
