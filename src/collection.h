#pragma once
#include "capture_failure.h"
#include "snapshot.h"
#include <chrono>
#include <cstdint>
#include <expected>
#include <optional>

struct collection_failure
{
    capture_failure native;
    capture_failure fallback;
};

struct collected_snapshot
{
    process_rows rows;
    // Why native collection failed. A snapshot is degraded exactly when this is present.
    std::optional<capture_failure> cause = std::nullopt;
};

using collection_result = std::expected<collected_snapshot, collection_failure>;

auto collect_processes() -> collection_result;

auto active_processor_count() -> std::optional<std::uint32_t>;

auto time_asleep() -> std::chrono::steady_clock::duration;
