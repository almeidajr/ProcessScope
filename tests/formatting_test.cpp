#include "formatting.h"
#include <gtest/gtest.h>

#include <cstdint>
#include <format>
#include <locale>
#include <optional>
#include <ranges>
#include <string>
#include <wil/resource.h>

TEST(memory_text, shows_one_decimal_and_rounds_ties_up)
{
    EXPECT_EQ(memory_text(104'858), "0.1");
    EXPECT_EQ(memory_text(157'286), "0.1");
    EXPECT_EQ(memory_text(157'287), "0.2");
    EXPECT_EQ(memory_text(262'143), "0.2");
    // A quarter and three quarters of a MiB are the only exact ties.
    EXPECT_EQ(memory_text(262'144), "0.3");
    EXPECT_EQ(memory_text(786'431), "0.7");
    EXPECT_EQ(memory_text(786'432), "0.8");
    EXPECT_EQ(memory_text(996'147), "0.9");
    EXPECT_EQ(memory_text(996'148), "1.0");
    EXPECT_EQ(memory_text(1'048'576), "1.0");
    EXPECT_EQ(memory_text(1'310'720), "1.3");
    EXPECT_EQ(memory_text(UINT64_MAX), "17592186044416.0");
}

TEST(memory_text, distinguishes_zero_tiny_and_unavailable_values)
{
    EXPECT_EQ(memory_text(0), "0.0");
    EXPECT_EQ(memory_text(1), "<0.1");
    EXPECT_EQ(memory_text(104'857), "<0.1");
    EXPECT_EQ(memory_text(std::nullopt), "N/A");
}

TEST(cpu_usage_text, shows_one_decimal)
{
    EXPECT_EQ(cpu_usage_text(0.1), "0.1%");
    EXPECT_EQ(cpu_usage_text(0.14999), "0.1%");
    EXPECT_EQ(cpu_usage_text(0.15), "0.2%");
    EXPECT_EQ(cpu_usage_text(99.94999), "99.9%");
    EXPECT_EQ(cpu_usage_text(99.95), "100.0%");
    EXPECT_EQ(cpu_usage_text(100.0), "100.0%");
}

TEST(cpu_usage_text, distinguishes_zero_tiny_and_unavailable_values)
{
    EXPECT_EQ(cpu_usage_text(0.0), "0.0%");
    EXPECT_EQ(cpu_usage_text(0.00001), "<0.1%");
    EXPECT_EQ(cpu_usage_text(0.09999), "<0.1%");
    EXPECT_EQ(cpu_usage_text(std::nullopt), "N/A");
}

TEST(cpu_usage_text, rounds_every_tie_up)
{
    // One tick is 100 ns of a second on one processor.
    constexpr auto ticks_per_tenth = 10'000;
    constexpr auto ticks_per_percent = 100'000.0;
    constexpr auto tenths_in_full = 1'000;
    const auto text = [](int tenths) {
        constexpr auto tenths_per_percent = 10;
        return std::format("{}.{}%", tenths / tenths_per_percent, tenths % tenths_per_percent);
    };
    for (const auto tenths : std::views::iota(1, tenths_in_full))
    {
        const auto tie = (tenths * ticks_per_tenth) + (ticks_per_tenth / 2);
        EXPECT_EQ(cpu_usage_text((tie - 1) / ticks_per_percent), text(tenths));
        EXPECT_EQ(cpu_usage_text(tie / ticks_per_percent), text(tenths + 1));
    }
}

TEST(number_text, uses_a_period_in_every_locale)
{
    const auto previous = std::locale::global(std::locale("de-DE", std::locale::all));
    const auto restore = wil::scope_exit([&previous] { std::locale::global(previous); });
    EXPECT_EQ(memory_text(1'572'864'000), "1500.0");
    EXPECT_EQ(cpu_usage_text(12.5), "12.5%");
}

TEST(escaped_name, keeps_ordinary_characters)
{
    EXPECT_EQ(escaped_name(""), "");
    EXPECT_EQ(escaped_name(" ~\\é漢🌍\u{a0}\u{fffd}.exe"), " ~\\é漢🌍\u{a0}\u{fffd}.exe");
    // The neighbors of the escaped ranges.
    EXPECT_EQ(escaped_name("\u{2027}\u{202f}\u{2065}\u{206a}"), "\u{2027}\u{202f}\u{2065}\u{206a}");
}

TEST(escaped_name, escapes_controls_and_line_separators)
{
    EXPECT_EQ(escaped_name("a\t\r\n\x{1b}\x{1f}\x{7f}\u{80}\u{85}\u{9f}\u{2028}\u{2029}.exe"),
              "a\\u0009\\u000d\\u000a\\u001b\\u001f\\u007f\\u0080\\u0085\\u009f\\u2028\\u2029.exe");
    EXPECT_EQ(escaped_name({"\0b", 2}), "\\u0000b");
}

TEST(escaped_name, escapes_every_text_direction_character)
{
    // clang-tidy requires each literal to close the directions that it opens.
    EXPECT_EQ(escaped_name("a\u{202a}\u{202c}\u{202b}\u{202c}\u{202d}\u{202c}\u{202e}\u{202c}fdp.exe"),
              "a\\u202a\\u202c\\u202b\\u202c\\u202d\\u202c\\u202e\\u202cfdp.exe");
    EXPECT_EQ(escaped_name("\u{2066}\u{2069}\u{2067}\u{2069}\u{2068}\u{2069}"),
              "\\u2066\\u2069\\u2067\\u2069\\u2068\\u2069");
}

TEST(escaped_name, keeps_a_truncated_character)
{
    EXPECT_EQ(escaped_name("a\xe2"), "a\xe2");
    EXPECT_EQ(escaped_name("a\xe2\x80"), "a\xe2\x80");
    EXPECT_EQ(escaped_name("a\xe2\x81"), "a\xe2\x81");
}

TEST(throwaway, fails_with_a_sonarqube_issue)
{
    const auto one = []() -> int { return 1; };
    EXPECT_EQ(one(), 2);
}
