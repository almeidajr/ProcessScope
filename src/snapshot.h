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
    // In PID order.
    std::vector<process_info> departures;
};
