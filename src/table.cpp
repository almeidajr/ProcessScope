#include "table.h"
#include "snapshot.h"
#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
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

static auto render_rows(auto& rows, auto get_info, std::string_view name_heading) -> std::string
{
    // Even UINT64_MAX rounds to 17 characters, so both headers cover every value.
    auto table = std::format("       PID  Working Set (MiB)  Private Bytes (MiB)  {}\n", name_heading);
    static constexpr auto row_format = "{:10}  {:>17}  {:>19}  ";
    std::ranges::sort(rows, {}, [get_info](const auto& row) -> std::uint32_t { return get_info(row).pid; });
    for (const auto& row : rows)
    {
        const auto& info = get_info(row);
        if constexpr (requires { row.memory; })
        {
            table += std::format(row_format, info.pid, mib(row.memory.working_set), mib(row.memory.private_bytes));
        }
        else
        {
            table += std::format(row_format, info.pid, "N/A", "N/A");
        }
        append_name(table, info.executable);
        table += '\n';
    }
    return table;
}

static auto render_table(process_snapshot snapshot, std::string_view name_heading) -> std::string
{
    if (auto* rows = std::get_if<std::vector<measured_process>>(&snapshot))
    {
        return render_rows(*rows, std::mem_fn(&measured_process::info), name_heading);
    }
    return render_rows(std::get<std::vector<process_info>>(snapshot), std::identity{}, name_heading);
}

auto process_table(process_snapshot snapshot) -> std::string
{
    return render_table(std::move(snapshot), "Executable");
}

auto monitoring_table(process_snapshot snapshot) -> std::string
{
    return render_table(std::move(snapshot), "Name");
}
