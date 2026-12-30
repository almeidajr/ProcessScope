#include "formatting.h"
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

auto memory_text(std::optional<std::uint64_t> bytes) -> std::string
{
    constexpr std::uint64_t unit = 1048576;
    constexpr auto scale = 10U;
    if (!bytes.has_value())
    {
        return "N/A";
    }
    if (*bytes > 0 && *bytes <= unit / scale)
    {
        return "<0.1";
    }
    const auto tenths = (((*bytes % unit) * scale) + (unit / 2)) / unit;
    return std::format("{}.{}", (*bytes / unit) + (tenths / scale), tenths % scale);
}

auto cpu_usage_text(std::optional<double> percentage) -> std::string
{
    constexpr auto smallest_shown = 0.1;
    if (!percentage.has_value())
    {
        return "N/A";
    }
    if (*percentage > 0 && *percentage < smallest_shown)
    {
        return "<0.1%";
    }
    // Rounds ties up before formatting, which would round the binary value just below or above a tie.
    constexpr auto tenths = 10;
    return std::format("{:.1f}%", std::round(*percentage * tenths) / tenths);
}

auto escaped_name(std::string_view name) -> std::string
{
    std::string text;
    while (!name.empty())
    {
        constexpr auto first_c1 = "\u{80}";
        constexpr auto last_c1 = "\u{9f}";
        const auto triple = name.substr(0, 3);
        if (const auto byte = static_cast<unsigned char>(name.front()); byte < ' ' || byte == '\x{7f}')
        {
            text += std::format("\\u{:04x}", byte);
        }
        else if (const auto pair = name.substr(0, 2); pair >= first_c1 && pair <= last_c1)
        {
            // UTF-8 encodes C1 as 0xC2 followed by the control's code point.
            text += std::format("\\u{:04x}", static_cast<unsigned char>(pair.back()));
            name.remove_prefix(1);
        }
        // The bounds are the neighbors of each range, because clang-tidy rejects unclosed directions in literals.
        else if (triple > "\u{2027}" && triple < "\u{202f}")
        {
            // UTF-8 encodes U+2000 to U+203F as 0xE2 0x80 followed by 0x80 to 0xBF.
            constexpr auto offset = 0x80;
            text += std::format("\\u20{:02x}", static_cast<unsigned char>(triple.back()) - offset);
            name.remove_prefix(2);
        }
        else if (triple > "\u{2065}" && triple < "\u{206a}")
        {
            // UTF-8 encodes U+2040 to U+207F as 0xE2 0x81 followed by 0x80 to 0xBF.
            constexpr auto offset = 0x40;
            text += std::format("\\u20{:02x}", static_cast<unsigned char>(triple.back()) - offset);
            name.remove_prefix(2);
        }
        else
        {
            text += name.front();
        }
        name.remove_prefix(1);
    }
    return text;
}
