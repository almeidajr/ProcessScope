#include "monitoring_view.h"
#include "window_style.h"
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <optional>
#include <ranges>
#include <tuple>
#include <utility>
#include <vector>

TEST(window_style, uses_the_chosen_fonts_and_sizes_at_100_percent)
{
    const auto style = choose_style({});
    EXPECT_EQ(style.text.family, "Segoe UI Variable Text");
    EXPECT_EQ(style.text.size, 14);
    EXPECT_EQ(style.numbers.family, "Cascadia Code");
    EXPECT_EQ(style.icons.family, "Segoe Fluent Icons");
    EXPECT_EQ(style.numbers.size, 14);
    EXPECT_EQ(style.button_height, 32);
    EXPECT_EQ(style.button_margin, 4);
    EXPECT_EQ(style.pause_button_width, 96);
    EXPECT_EQ(style.interval_button_width, 180);
    EXPECT_EQ(style.icons.size, 20);
    EXPECT_EQ(style.message_margin, 16);
    EXPECT_EQ(style.message_gap, 12);
    EXPECT_EQ(style.message_padding, 12);
    EXPECT_EQ(style.status_line_height, 21);
    EXPECT_EQ(style.column_widths, (std::array{400, 96, 80, 140, 140}));
    EXPECT_EQ(style.window_width, 900);
    EXPECT_EQ(style.window_height, 760);
}

using row_colors = std::array<std::uint32_t, 4>;

// Of a new row, of an ended row and its text, and around the selection.
static auto row_colors_of(const color_style& colors) -> row_colors
{
    return {colors.arrived_background, colors.ended_background, colors.ended_text, colors.selection_outline};
}

static auto message_colors(const color_style& colors, message_kind kind) -> std::pair<std::uint32_t, std::uint32_t>
{
    const auto& message = colors.messages.at(std::to_underlying(kind));
    return {message.background, message.icon_color};
}

static void expect_light_colors(const style_settings& settings)
{
    const auto colors = choose_style(settings).colors;
    EXPECT_FALSE(colors.is_dark);
    EXPECT_EQ((std::pair{colors.background, colors.foreground}), (std::pair{std::nullopt, std::nullopt}));
    EXPECT_EQ(row_colors_of(colors), (row_colors{0xDDF4DD, 0xFAE2E2, 0x5F5F5F, 0x767676}));
    EXPECT_EQ(message_colors(colors, message_kind::degraded), (std::pair{0xFFF4CEU, 0x9D5D00U}));
    EXPECT_EQ(message_colors(colors, message_kind::failed), (std::pair{0xFDE7E9U, 0xC42B1CU}));
    EXPECT_EQ(message_colors(colors, message_kind::recovered), (std::pair{0xDFF6DDU, 0x0F7B0FU}));
}

TEST(window_style, uses_the_chosen_light_colors_without_the_dark_setting_or_theme)
{
    expect_light_colors({});
    expect_light_colors({.is_dark = false, .has_dark_theme = true});
    expect_light_colors({.is_dark = true, .has_dark_theme = false});
}

TEST(window_style, uses_the_chosen_dark_colors_with_the_dark_setting_and_theme)
{
    const auto colors = choose_style({.is_dark = true, .has_dark_theme = true}).colors;
    EXPECT_TRUE(colors.is_dark);
    EXPECT_EQ((std::pair{colors.background, colors.foreground}), (std::pair{0x202020U, 0xFFFFFFU}));
    EXPECT_EQ(row_colors_of(colors), (row_colors{0x1E4226, 0x4C2629, 0xB8B8B8, 0x9A9A9A}));
    EXPECT_EQ(message_colors(colors, message_kind::degraded), (std::pair{0x433519U, 0xFCE100U}));
    EXPECT_EQ(message_colors(colors, message_kind::failed), (std::pair{0x442726U, 0xFF99A4U}));
    EXPECT_EQ(message_colors(colors, message_kind::recovered), (std::pair{0x2B3D1BU, 0x6CCB5FU}));
}

TEST(window_style, colors_a_stop_like_a_failure)
{
    for (const bool is_dark : {false, true})
    {
        const auto colors = choose_style({.is_dark = is_dark, .has_dark_theme = true}).colors;
        EXPECT_EQ(message_colors(colors, message_kind::stopped), message_colors(colors, message_kind::failed));
    }
}

TEST(window_style, changes_only_colors_with_the_dark_setting)
{
    const auto sizes_and_icons = [](bool is_dark) {
        const auto style =
            choose_style({.display_dpi = 144, .text_percent = 150, .is_dark = is_dark, .has_dark_theme = true});
        return std::tuple{style.text.size, style.button_height, style.column_widths, style.window_width,
                          style.colors.messages | std::views::transform(&message_style::icon) |
                              std::ranges::to<std::vector>()};
    };
    EXPECT_EQ(sizes_and_icons(true), sizes_and_icons(false));
}

TEST(window_style, grows_everything_with_the_display_scale)
{
    const auto style = choose_style({.display_dpi = 144});
    EXPECT_EQ(style.text.size, 21);
    EXPECT_EQ(style.numbers.size, 21);
    EXPECT_EQ(style.button_height, 48);
    EXPECT_EQ(style.button_margin, 6);
    EXPECT_EQ(style.pause_button_width, 144);
    EXPECT_EQ(style.interval_button_width, 270);
    EXPECT_EQ(style.icons.size, 30);
    EXPECT_EQ(style.message_margin, 24);
    EXPECT_EQ(style.message_gap, 18);
    EXPECT_EQ(style.message_padding, 18);
    EXPECT_EQ(style.status_line_height, 32);
    EXPECT_EQ(style.column_widths, (std::array{600, 144, 120, 210, 210}));
    EXPECT_EQ(style.window_width, 1350);
    EXPECT_EQ(style.window_height, 1140);
}

TEST(window_style, grows_text_but_not_the_window_with_the_text_size)
{
    const auto style = choose_style({.display_dpi = 192, .text_percent = 225});
    EXPECT_EQ(style.text.size, 63);
    EXPECT_EQ(style.numbers.size, 63);
    EXPECT_EQ(style.button_height, 144);
    EXPECT_EQ(style.button_margin, 18);
    EXPECT_EQ(style.pause_button_width, 432);
    EXPECT_EQ(style.interval_button_width, 810);
    EXPECT_EQ(style.icons.size, 40);
    EXPECT_EQ(style.message_margin, 32);
    EXPECT_EQ(style.message_gap, 24);
    EXPECT_EQ(style.message_padding, 24);
    EXPECT_EQ(style.status_line_height, 95);
    EXPECT_EQ(style.column_widths, (std::array{1800, 432, 360, 630, 630}));
    EXPECT_EQ(style.window_width, 1800);
    EXPECT_EQ(style.window_height, 1520);
}
