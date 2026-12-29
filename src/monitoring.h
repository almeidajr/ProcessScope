#pragma once
#include "collection.h"
#include "sleep_time.h"
#include "snapshot.h"
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <stop_token>

// Tells the consumer when the problem behind a degraded or failed attempt is new, changed or over.
enum class monitoring_notice : std::uint8_t
{
    none,
    warning,
    recovery
};

struct monitoring_observation
{
    std::uint64_t number;
    // Both times are read when the capture completes, close to when Windows supplied the counters.
    std::chrono::system_clock::time_point completed_at;
    std::optional<std::chrono::steady_clock::duration> since_previous;
    monitoring_notice notice;
    collection_result result;
    // Empty when the attempt failed.
    process_changes changes;
};

// Returns at the given time, or immediately once cancellation is requested.
void wait_for_start(const std::stop_token& cancellation, std::chrono::steady_clock::time_point start);

struct monitoring_api
{
    std::function<collection_result()> capture = &collect_processes;
    std::function<std::chrono::steady_clock::time_point()> now = &std::chrono::steady_clock::now;
    std::function<std::chrono::system_clock::time_point()> wall_clock = &std::chrono::system_clock::now;
    std::function<std::uint32_t()> processor_count = &active_processor_count;
    std::function<void(const std::stop_token&, std::chrono::steady_clock::time_point)> wait = &wait_for_start;
    // A changed value means that the computer has resumed from sleep.
    std::function<std::chrono::steady_clock::duration()> time_asleep = &::time_asleep;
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
