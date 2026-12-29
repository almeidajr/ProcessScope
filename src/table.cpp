#include "table.h"
#include "snapshot.h"
#include <algorithm>
#include <cstdint>
#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

static void append_name(std::string& table, std::string_view name)
{
    while (!name.empty())
    {
        constexpr auto first_c1 = "\u{80}";
        constexpr auto last_c1 = "\u{9f}";
        if (const auto byte = static_cast<unsigned char>(name.front()); byte < ' ' || byte == '\x{7f}')
        {
            table += std::format("\\u{:04x}", byte);
        }
        else if (const auto pair = name.substr(0, 2); pair >= first_c1 && pair <= last_c1)
        {
            // UTF-8 encodes C1 as 0xC2 followed by the control's code point.
            table += std::format("\\u{:04x}", static_cast<unsigned char>(pair.back()));
            name.remove_prefix(1);
        }
        else if (name.starts_with("\u{2028}") || name.starts_with("\u{2029}"))
        {
            table += name.starts_with("\u{2028}") ? "\\u2028" : "\\u2029";
            name.remove_prefix(2);
        }
        else
        {
            table += name.front();
        }
        name.remove_prefix(1);
    }
}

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
static constexpr std::string_view headings = "       PID  Working Set (MiB)  Private Bytes (MiB)  ";

static void append_row(std::string& table, const process_info& info, const process_memory* memory)
{
    table += std::format("{:10}  {:>17}  {:>19}  ", info.pid, memory != nullptr ? mib(memory->working_set) : "N/A",
                         memory != nullptr ? mib(memory->private_bytes) : "N/A");
    append_name(table, info.executable);
    table += '\n';
}

static void append_row(std::string& table, const measured_process& row)
{
    append_row(table, row.info, &row.memory);
}

static void append_row(std::string& table, const process_info& row)
{
    append_row(table, row, nullptr);
}

static auto pid_of(const measured_process& row) -> std::uint32_t
{
    return row.info.pid;
}

static auto pid_of(const process_info& row) -> std::uint32_t
{
    return row.pid;
}

auto process_table(process_snapshot snapshot) -> std::string
{
    auto table = std::format("{}Executable\n", headings);
    const auto append_rows = [&table](auto& rows) {
        std::ranges::sort(rows, {}, [](const auto& row) { return pid_of(row); });
        for (const auto& row : rows)
        {
            append_row(table, row);
        }
    };
    std::visit(append_rows, snapshot);
    return table;
}

static auto marker(process_change change) -> std::string_view
{
    switch (change)
    {
    case process_change::none:
        return "";
    case process_change::arrival:
        return "+";
    case process_change::unknown_continuity:
        return "?";
    }
    std::unreachable();
}

auto monitoring_table(const process_snapshot& snapshot, const process_changes& changes) -> std::string
{
    std::vector<std::pair<std::uint32_t, std::string>> lines;
    const auto add_line = [&lines](std::string_view change, const auto& row) {
        auto line = std::format("{:<6}  ", change);
        append_row(line, row);
        lines.emplace_back(pid_of(row), std::move(line));
    };
    for (const auto& departure : changes.departures)
    {
        add_line("\u{2212}", departure);
    }
    const auto add_rows = [&add_line, &changes](const auto& rows) {
        for (const auto& [row, change] : std::views::zip(rows, changes.rows))
        {
            add_line(marker(change), row);
        }
    };
    std::visit(add_rows, snapshot);
    // Stable, so that a departure stays before the arrival that reused its PID.
    std::ranges::stable_sort(lines, {}, [](const auto& line) { return line.first; });
    auto table = std::format("Change  {}Name\n", headings);
    for (const auto& [pid, line] : lines)
    {
        table += line;
    }
    return table;
}
