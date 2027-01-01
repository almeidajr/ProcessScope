#include "monitoring_view_test_support.h"

#include "collection.h"
#include "monitoring.h"
#include "monitoring_view.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <algorithm>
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

auto make_view() -> monitoring_view
{
    // Always three hours behind UTC.
    return monitoring_view{*std::chrono::locate_zone("America/Fortaleza")};
}

auto process(std::uint32_t pid, std::string name) -> observed_process
{
    return {.row = {.info = {.pid = pid, .executable = std::move(name)},
                    .memory = process_memory{.working_set = mib, .private_bytes = 2 * mib},
                    .creation_time = pid},
            .cpu_usage = std::nullopt};
}

auto process(std::uint32_t pid, std::string name, double cpu_usage) -> observed_process
{
    auto result = process(pid, std::move(name));
    result.cpu_usage = cpu_usage;
    return result;
}

auto bare_process(std::uint32_t pid, std::string name) -> observed_process
{
    return {.row = {.info = {.pid = pid, .executable = std::move(name)}}, .cpu_usage = std::nullopt};
}

auto observation_at(std::chrono::seconds time, std::expected<observed_snapshot, collection_failure> outcome)
    -> monitoring_observation
{
    return {.number = static_cast<std::uint64_t>(time.count()) + 1,
            .completed_at = session_wall_start + time,
            .since_previous = std::nullopt,
            .outcome = std::move(outcome)};
}

auto show_outcome(monitoring_view& view, std::chrono::seconds time,
                  std::expected<observed_snapshot, collection_failure> outcome) -> bool
{
    const bool has_problem = !outcome || outcome->cause.has_value();
    return view.observe(observation_at(time, std::move(outcome)),
                        {.has_problem = has_problem, .is_screen_reader_flag_set = false}, session_start + time);
}

auto show(monitoring_view& view, std::chrono::seconds time, std::initializer_list<observed_process> processes) -> bool
{
    return show_outcome(view, time, observed_snapshot{.processes = vector_of(processes), .cause = std::nullopt});
}

auto show_degraded(monitoring_view& view, std::chrono::seconds time, std::initializer_list<observed_process> processes)
    -> bool
{
    return show_outcome(view, time, observed_snapshot{.processes = vector_of(processes), .cause = denied});
}

auto show_failed(monitoring_view& view, std::chrono::seconds time) -> bool
{
    return show_outcome(view, time, std::unexpected(both_failed));
}

auto column(const monitoring_view& view, table_column shown) -> std::vector<std::string>
{
    std::vector<std::string> cells;
    std::ranges::transform(view.rows(), std::back_inserter(cells),
                           [shown](const auto& row) { return row.cells.at(std::to_underlying(shown)); }, {});
    return cells;
}

auto pids(const monitoring_view& view) -> std::vector<std::string>
{
    return column(view, table_column::pid);
}

auto cpu_usages(const monitoring_view& view) -> std::vector<std::string>
{
    return column(view, table_column::cpu_usage);
}

auto names(const monitoring_view& view) -> std::vector<std::string>
{
    return column(view, table_column::name);
}

auto texts(std::initializer_list<std::string> values) -> std::vector<std::string>
{
    return vector_of(values);
}

void select(monitoring_view& view, std::size_t row)
{
    view.set_position({.selected = row, .focused = row});
}

auto position(const monitoring_view& view) -> std::pair<optional_row, optional_row>
{
    const auto [selected, focused] = view.position();
    return {selected, focused};
}

void sort_by(monitoring_view& view, std::chrono::seconds time, table_column column)
{
    view.sort_by(column, session_start + time);
}

void show_with_screen_reader_flag(monitoring_view& view, std::chrono::seconds time,
                                  std::initializer_list<observed_process> processes)
{
    view.observe(observation_at(time, observed_snapshot{.processes = vector_of(processes), .cause = std::nullopt}),
                 {.has_problem = false, .is_screen_reader_flag_set = true}, session_start + time);
}

void expect_new_session(monitoring_view& view)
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
