#include "table.h"
#include "formatting.h"
#include "snapshot.h"
#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

static auto mib(std::uint64_t bytes) -> std::string
{
    constexpr std::uint64_t unit = 1048576;
    constexpr auto scale = 100U;
    const auto fraction = (((bytes % unit) * scale) + (unit / 2)) / unit;
    if (bytes != 0 && bytes < unit && fraction == 0)
    {
        return "<0.01";
    }
    return std::format("{}.{:02}", (bytes / unit) + (fraction / scale), fraction % scale);
}

// Even UINT64_MAX rounds to 17 characters, so these headings cover every value.
static constexpr std::string_view memory_headings = "Working Set (MiB)  Private Bytes (MiB)  ";

static void append_row(std::string& table, const process_info& info, const std::optional<process_memory>& memory,
                       std::string_view cpu_column)
{
    table += std::format("{:10}  {}{:>17}  {:>19}  ", info.pid, cpu_column, memory ? mib(memory->working_set) : "N/A",
                         memory ? mib(memory->private_bytes) : "N/A");
    table += escaped_name(info.executable);
    table += '\n';
}

auto process_table(process_rows rows) -> std::string
{
    auto table = std::format("       PID  {}Executable\n", memory_headings);
    std::ranges::sort(rows, {}, [](const auto& row) { return row.info.pid; });
    for (const auto& row : rows)
    {
        append_row(table, row.info, row.memory, "");
    }
    return table;
}

static auto marker(process_change change) -> std::string_view
{
    using enum process_change;
    switch (change)
    {
    case none:
        return "";
    case arrival:
        return "+";
    case unknown_continuity:
        return "?";
    }
    std::unreachable();
}

auto monitoring_table(std::span<const observed_process> processes, std::span<const process_info> departures)
    -> std::string
{
    std::vector<std::pair<std::uint32_t, std::string>> lines;
    const auto add_line = [&lines](std::string_view change, const process_info& info,
                                   const std::optional<process_memory>& memory, std::optional<double> cpu_usage) {
        auto line = std::format("{:<6}  ", change);
        append_row(line, info, memory, std::format("{:>6}  ", cpu_usage_text(cpu_usage)));
        lines.emplace_back(info.pid, std::move(line));
    };
    for (const auto& departure : departures)
    {
        add_line("\u{2212}", departure, std::nullopt, std::nullopt);
    }
    for (const auto& [row, change, cpu_usage] : processes)
    {
        add_line(marker(change), row.info, row.memory, cpu_usage);
    }
    // Stable, so that a departure stays before the arrival that reused its PID.
    std::ranges::stable_sort(lines, {}, [](const auto& line) { return line.first; });
    auto table = std::format("Change         PID     CPU  {}Name\n", memory_headings);
    for (const auto& [pid, line] : lines)
    {
        table += line;
    }
    return table;
}
