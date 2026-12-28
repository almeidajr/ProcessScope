#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct process_row
{
    std::uint32_t pid;
    std::string executable;
};

auto process_table(std::vector<process_row> rows) -> std::string;
