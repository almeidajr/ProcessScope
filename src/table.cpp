#include "table.h"
#include "snapshot.h"
#include <algorithm>
#include <format>
#include <string>
#include <string_view>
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

auto process_table(std::vector<process_info> rows) -> std::string
{
    std::ranges::sort(rows, {}, &process_info::pid);
    std::string table = "       PID Executable\n";
    for (const auto& row : rows)
    {
        table += std::format("{:10} ", row.pid);
        append_name(table, row.executable);
        table += '\n';
    }
    return table;
}
