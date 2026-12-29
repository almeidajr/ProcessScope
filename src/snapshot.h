#pragma once
#include <cstdint>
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
};

using measured_processes = std::vector<measured_process>;
using listed_processes = std::vector<process_info>;
using process_snapshot = std::variant<measured_processes, listed_processes>;
