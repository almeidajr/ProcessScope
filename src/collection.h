#pragma once
#include "capture_failure.h"
#include "snapshot.h"
#include <chrono>
#include <cstdint>
#include <expected>
#include <utility>
#include <variant>

struct collection_failure
{
    capture_failure native;
    capture_failure fallback;
};

struct measured_snapshot
{
    measured_processes rows;
};

class fallback_snapshot
{
  public:
    fallback_snapshot(listed_processes processes, capture_failure cause) : entries(std::move(processes)), failure(cause)
    {
    }

    [[nodiscard]] auto rows() const& -> const listed_processes&
    {
        return entries;
    }
    [[nodiscard]] auto rows() && -> listed_processes
    {
        return std::move(entries);
    }
    [[nodiscard]] auto native() const -> capture_failure
    {
        return failure;
    }

  private:
    listed_processes entries;
    capture_failure failure;
};

using collected_snapshot = std::variant<measured_snapshot, fallback_snapshot>;
using collection_result = std::expected<collected_snapshot, collection_failure>;

auto collect_processes() -> collection_result;

// Returns zero if Windows reports a failure.
auto active_processor_count() -> std::uint32_t;

auto time_asleep() -> std::chrono::steady_clock::duration;
