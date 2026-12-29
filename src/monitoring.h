#pragma once
#include "capture_failure.h"
#include "clock.h"
#include "collection.h"
#include "snapshot.h"
#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <stop_token>
#include <variant>
#include <vector>

struct observed_snapshot
{
    std::vector<observed_process> processes;
    std::vector<process_info> departures;
    // Why native collection failed. A snapshot is degraded exactly when this is present.
    std::optional<capture_failure> cause;
};

// Why a snapshot is degraded, or why an attempt has none.
using monitoring_problem = std::variant<capture_failure, collection_failure>;

struct monitoring_recovery
{
};

// Empty, a warning about a new problem, or a recovery.
using monitoring_notice = std::variant<std::monostate, monitoring_problem, monitoring_recovery>;

struct monitoring_observation
{
    std::uint64_t number;
    std::chrono::system_clock::time_point completed_at;
    std::optional<std::chrono::steady_clock::duration> since_previous;
    monitoring_notice notice;
    std::expected<observed_snapshot, collection_failure> outcome;
};

struct monitoring_api
{
    std::function<collection_result()> capture = &collect_processes;
    std::function<std::optional<std::uint32_t>()> processor_count = &active_processor_count;
    monitoring_clock clock = {};
};

inline constexpr std::chrono::milliseconds minimum_monitoring_interval{100};

struct monitoring_session
{
    std::chrono::milliseconds interval;
    std::stop_token cancellation;
    std::function<void(monitoring_observation)> consumer;
};

// Runs on the calling thread until cancellation, calling the consumer once per completed attempt.
// Throws std::invalid_argument for an interval below the minimum. Exceptions from the consumer end monitoring.
void run_monitoring(const monitoring_session& session, const monitoring_api& api);
