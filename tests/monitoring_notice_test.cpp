#include "capture_failure.h"
#include "collection.h"
#include "monitoring.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <chrono>
#include <expected>
#include <initializer_list>
#include <utility>
#include <vector>

static constexpr native_failure denied{.operation = native_operation::query, .status = -1};
static constexpr windows_failure no_snapshot{.operation = windows_operation::create_snapshot, .error = 5};

static auto failed(capture_failure native, capture_failure fallback) -> collection_result
{
    return std::unexpected(collection_failure{.native = native, .fallback = fallback});
}

static auto degraded(capture_failure native) -> collection_result
{
    return fallback_snapshot{listed_processes{}, native};
}

using step = std::pair<collection_result, monitoring_notice>;

static void expect_notices(std::initializer_list<step> steps)
{
    std::vector<attempt> script;
    std::vector<monitoring_notice> expected;
    for (const auto& [result, notice] : steps)
    {
        script.push_back({.result = result});
        expected.push_back(notice);
    }
    const auto session = run_script(script, std::chrono::seconds{1});
    std::vector<monitoring_notice> delivered;
    delivered.reserve(session.observations.size());
    for (const auto& observation : session.observations)
    {
        delivered.push_back(observation.notice);
    }
    EXPECT_EQ(delivered, expected);
}

TEST(monitoring_notice, warns_once_per_problem_and_announces_recovery_once)
{
    using enum monitoring_notice;
    expect_notices({{failed(denied, no_snapshot), warning},
                    {failed(denied, no_snapshot), none},
                    {degraded(denied), warning},
                    {measured_snapshot{}, recovery},
                    {measured_snapshot{}, none}});
}

TEST(monitoring_notice, warns_again_when_a_problem_returns_after_recovery)
{
    using enum monitoring_notice;
    expect_notices({{measured_snapshot{}, none},
                    {degraded(denied), warning},
                    {degraded(denied), none},
                    {measured_snapshot{}, recovery},
                    {degraded(denied), warning}});
}

static void expect_distinct(const collection_result& first, const collection_result& second)
{
    using enum monitoring_notice;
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
