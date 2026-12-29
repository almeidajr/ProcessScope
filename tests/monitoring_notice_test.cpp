#include "capture_failure.h"
#include "collection.h"
#include "monitoring.h"
#include "scripted_monitoring.h"
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <expected>
#include <initializer_list>
#include <utility>
#include <variant>
#include <vector>

static auto failed(capture_failure native, capture_failure fallback) -> collection_result
{
    return std::unexpected(collection_failure{.native = native, .fallback = fallback});
}

static auto degraded(capture_failure native) -> collection_result
{
    return collected_snapshot{.rows = {}, .cause = native};
}

namespace
{
enum class notice_kind : std::uint8_t
{
    none,
    warning,
    recovery
};
} // namespace

static auto kind_of(const monitoring_notice& notice) -> notice_kind
{
    using enum notice_kind;
    if (std::holds_alternative<monitoring_problem>(notice))
    {
        return warning;
    }
    return std::holds_alternative<monitoring_recovery>(notice) ? recovery : none;
}

using step = std::pair<collection_result, notice_kind>;

static void expect_notices(std::initializer_list<step> steps)
{
    std::vector<attempt> script;
    std::vector<notice_kind> expected;
    for (const auto& [result, notice] : steps)
    {
        script.push_back({.result = result});
        expected.push_back(notice);
    }
    const auto session = run_script(script, std::chrono::seconds{1});
    std::vector<notice_kind> delivered;
    delivered.reserve(session.observations.size());
    for (const auto& observation : session.observations)
    {
        delivered.push_back(kind_of(observation.notice));
    }
    EXPECT_EQ(delivered, expected);
}

TEST(monitoring_notice, warns_once_per_problem_and_announces_recovery_once)
{
    using enum notice_kind;
    expect_notices({{failed(denied, no_snapshot), warning},
                    {failed(denied, no_snapshot), none},
                    {degraded(denied), warning},
                    {collected_snapshot{}, recovery},
                    {collected_snapshot{}, none}});
}

TEST(monitoring_notice, warns_again_when_a_problem_returns_after_recovery)
{
    using enum notice_kind;
    expect_notices({{collected_snapshot{}, none},
                    {degraded(denied), warning},
                    {degraded(denied), none},
                    {collected_snapshot{}, recovery},
                    {degraded(denied), warning}});
}

static void expect_distinct(const collection_result& first, const collection_result& second)
{
    using enum notice_kind;
    expect_notices({{first, warning}, {second, warning}, {first, warning}, {first, none}});
}

TEST(monitoring_notice, warns_again_when_any_part_of_the_cause_changes)
{
    constexpr native_failure other_status{.operation = native_operation::query, .status = -2};
    constexpr native_failure other_operation{.operation = native_operation::capacity_limit, .status = -1};
    constexpr windows_failure other_error{.operation = windows_operation::create_snapshot, .error = 8};
    constexpr windows_failure other_step{.operation = windows_operation::first_entry, .error = 5};
    expect_distinct(degraded(denied), degraded(other_status));
    expect_distinct(degraded(denied), degraded(other_operation));
    expect_distinct(degraded(denied), degraded(no_snapshot));
    expect_distinct(degraded(validation_error::truncated_record), degraded(validation_error::invalid_offset));
    expect_distinct(degraded(denied), failed(denied, no_snapshot));
    expect_distinct(failed(denied, no_snapshot), failed(other_status, no_snapshot));
    expect_distinct(failed(denied, no_snapshot), failed(denied, other_error));
    expect_distinct(failed(denied, no_snapshot), failed(denied, other_step));
}

TEST(monitoring_notice, carries_the_failures_that_a_warning_reports)
{
    const std::array script{attempt{.result = degraded(denied)}, attempt{.result = failed(denied, no_snapshot)}};
    const auto session = run_script(script, std::chrono::seconds{1});
    ASSERT_EQ(session.observations.size(), 2U);
    const auto& fallback = std::get<monitoring_problem>(session.observations.at(0).notice);
    EXPECT_EQ(std::get<capture_failure>(fallback), capture_failure{denied});
    const auto& failure = std::get<collection_failure>(std::get<monitoring_problem>(session.observations.at(1).notice));
    EXPECT_EQ(failure.native, capture_failure{denied});
    EXPECT_EQ(failure.fallback, capture_failure{no_snapshot});
}
