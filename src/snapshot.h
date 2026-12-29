#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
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

struct measured_process
{
    process_info info;
    process_memory memory{};
    // Raw FILETIME ticks, or empty when Windows reports no valid time.
    std::optional<std::int64_t> creation_time = std::nullopt;
    // Cumulative 100 ns ticks, or empty when Windows reports a negative time.
    std::optional<std::int64_t> user_time = std::nullopt;
    std::optional<std::int64_t> kernel_time = std::nullopt;
};

using measured_processes = std::vector<measured_process>;
using listed_processes = std::vector<process_info>;
using process_snapshot = std::variant<measured_processes, listed_processes>;

enum class process_change : std::uint8_t
{
    none,
    arrival,
    unknown_continuity
};

// How a process snapshot differs from the preceding one.
struct process_changes
{
    // One entry per snapshot row, in the same order.
    std::vector<process_change> rows;
    // Unrounded percentages of the whole machine, one entry per snapshot row, or empty when unavailable.
    std::vector<std::optional<double>> cpu_usage;
    // In PID order.
    std::vector<process_info> departures;
};
