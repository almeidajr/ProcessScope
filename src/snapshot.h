#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct process_info
{
    std::uint32_t pid;
    std::string executable;
};

struct process_memory
{
    std::uint64_t working_set;
    std::uint64_t private_bytes;
};

struct process_row
{
    process_info info;
    // A fallback capture supplies none of the measurements below.
    std::optional<process_memory> memory = std::nullopt;
    // Raw FILETIME ticks, or empty when Windows reports no valid time.
    std::optional<std::int64_t> creation_time = std::nullopt;
    // Cumulative 100 ns ticks, or empty when Windows reports a negative time.
    std::optional<std::int64_t> user_time = std::nullopt;
    std::optional<std::int64_t> kernel_time = std::nullopt;
};

using process_rows = std::vector<process_row>;

enum class process_change : std::uint8_t
{
    none,
    arrival,
    unknown_continuity
};

struct observed_process
{
    process_row row;
    process_change change = process_change::none;
    // An unrounded percentage of the whole machine.
    std::optional<double> cpu_usage;
};
