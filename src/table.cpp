#include "table.h"
#include <algorithm>
#include <format>
#include <string>
#include <vector>

auto process_table(std::vector<process_row> rows) -> std::string
{
    std::ranges::sort(rows, {}, &process_row::pid);
    std::string table = "       PID Executable\n";
    for (const auto& row : rows)
    {
        table += std::format("{:10} {}\n", row.pid, row.executable);
    }
    return table;
}
