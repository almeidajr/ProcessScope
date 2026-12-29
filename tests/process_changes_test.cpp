#include "capture_failure.h"
#include "collection.h"
#include "monitoring.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <expected>
#include <format>
#include <initializer_list>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

static constexpr native_failure denied{.operation = native_operation::query, .status = -1};
static constexpr windows_failure no_snapshot{.operation = windows_operation::create_snapshot, .error = 5};

static auto row(std::uint32_t pid, std::optional<std::int64_t> creation_time, std::string name) -> measured_process
{
    return {.info = {.pid = pid, .executable = std::move(name)}, .creation_time = creation_time};
}

static auto native(std::initializer_list<measured_process> rows) -> attempt
{
    measured_snapshot snapshot;
    snapshot.rows.assign(rows);
    return {.result = std::move(snapshot)};
}

static auto fallback(std::initializer_list<std::uint32_t> pids) -> attempt
{
    listed_processes rows;
    for (const auto pid : pids)
    {
        rows.push_back({.pid = pid, .executable = "listed"});
    }
    return {.result = fallback_snapshot{std::move(rows), denied}};
}

static auto failed() -> attempt
{
    return {.result = std::unexpected(collection_failure{.native = denied, .fallback = no_snapshot})};
}

static auto describe(process_change change) -> std::string
{
    switch (change)
    {
    case process_change::none:
        return "";
    case process_change::arrival:
        return "+";
    case process_change::unknown_continuity:
        return "?";
    }
    return "invalid";
}

// Lists the changes as marked PIDs in snapshot order, then each departure with its name.
static auto describe(const monitoring_observation& observation) -> std::string
{
    std::string text;
    if (observation.result)
    {
        const auto append = [&observation, &text](const auto& rows, auto get_pid) {
            EXPECT_EQ(rows.size(), observation.changes.rows.size());
            for (const auto& [row, change] : std::views::zip(rows, observation.changes.rows))
            {
                text += std::format("{}{} ", describe(change), get_pid(row));
            }
        };
        if (const auto* measured = std::get_if<measured_snapshot>(&*observation.result))
        {
            append(measured->rows, [](const auto& row) { return row.info.pid; });
        }
        else
        {
            append(std::get<fallback_snapshot>(*observation.result).rows(), [](const auto& row) { return row.pid; });
        }
    }
    else
    {
        EXPECT_TRUE(observation.changes.rows.empty());
    }
    for (const auto& departure : observation.changes.departures)
    {
        text += std::format("-{} {} ", departure.pid, departure.executable);
    }
    return text;
}

static void expect_changes(std::initializer_list<attempt> script, std::initializer_list<std::string_view> expected)
{
    const auto session = run_script({script.begin(), script.size()}, std::chrono::seconds{1});
    ASSERT_EQ(session.observations.size(), expected.size());
    for (const auto& [observation, changes] : std::views::zip(session.observations, expected))
    {
        EXPECT_EQ(describe(observation), changes) << "observation " << observation.number;
    }
}

TEST(process_changes, reports_each_arrival_and_departure_once_in_any_snapshot_order)
{
    expect_changes({native({row(4, 1, "four"), row(1, 1, "one"), row(3, std::nullopt, "three")}),
                    native({row(2, std::nullopt, "two"), row(1, 1, "one"), row(0, 2, "zero")}),
                    native({row(0, 2, "zero"), row(1, 1, "one"), row(2, 2, "two")}),
                    native({row(0, 2, "zero"), row(4, 1, "four"), row(1, 1, "one"), row(2, 2, "two")})},
                   {"4 1 3 ", "+2 1 +0 -3 three -4 four ", "0 1 ?2 ", "0 +4 1 2 "});
}

TEST(process_changes, reports_a_reused_pid_as_a_departure_and_an_arrival)
{
    const auto after = native({row(2, 2, "new"), row(1, 2, "same")});
    expect_changes({native({row(1, 1, "same"), row(2, 1, "old")}), after, after},
                   {"1 2 ", "+2 +1 -1 same -2 old ", "2 1 "});
}

TEST(process_changes, reports_unknown_continuity_while_either_creation_time_is_unavailable)
{
    const auto known = native({row(1, 1, "a")});
    const auto unknown = native({row(1, std::nullopt, "a")});
    expect_changes({known, unknown, unknown, known, known}, {"1 ", "?1 ", "?1 ", "?1 ", "1 "});
}

TEST(process_changes, compares_across_native_and_fallback_snapshots)
{
    const auto recovered = native({row(4, 1, "a"), row(1, 1, "a")});
    expect_changes(
        {native({row(1, 1, "a"), row(2, 1, "native")}), fallback({3, 1}), fallback({1, 0}), recovered, recovered},
        {"1 2 ", "+3 ?1 -2 native ", "?1 +0 -3 listed ", "+4 ?1 -0 listed ", "4 1 "});
}

TEST(process_changes, starts_a_new_baseline_after_a_failed_attempt)
{
    expect_changes({failed(), native({row(1, 1, "a")}), failed(), native({row(2, 1, "b")}),
                    native({row(2, 1, "b"), row(3, 1, "c")}), failed(), fallback({4}), fallback({4, 1})},
                   {"", "1 ", "", "2 ", "2 +3 ", "", "4 ", "?4 +1 "});
}

TEST(process_changes, treats_an_empty_snapshot_as_a_baseline)
{
    expect_changes({native({}), native({row(1, 1, "a")}), native({})}, {"", "+1 ", "-1 a "});
}

// Windows can reuse a PID while it is still listing processes.
TEST(process_changes, tells_processes_with_a_repeated_pid_apart_by_creation_time)
{
    const auto old_process = row(1, 1, "old");
    const auto new_process = row(1, 2, "new");
    expect_changes({native({old_process}), native({new_process, old_process}), native({new_process}),
                    native({new_process, row(1, std::nullopt, "untimed")}), native({row(1, 3, "newest"), new_process})},
                   {"1 ", "+1 1 ", "1 -1 old ", "1 ?1 ", "?1 1 "});
}
