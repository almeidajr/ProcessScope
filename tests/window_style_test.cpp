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
    EXPECT_EQ((std::pair{style.filter_box_width, style.filter_box_height}), (std::pair{200, 25}));
    EXPECT_EQ(style.icons.size, 20);
    EXPECT_EQ(style.message_margin, 16);
    EXPECT_EQ(style.message_gap, 12);
    EXPECT_EQ(style.message_padding, 12);
    EXPECT_EQ(style.status_line_height, 21);
    EXPECT_EQ(style.column_widths, (std::array{400, 96, 80, 140, 140}));
    EXPECT_EQ(style.window_width, 900);
    EXPECT_EQ(style.window_height, 760);
}

using optional_color = std::optional<std::uint32_t>;
using row_colors = std::array<optional_color, 4>;

// Of a new row, of an ended row and its text, and around the selection.
static auto row_colors_of(const color_style& colors) -> row_colors
{
    return {colors.arrived_background, colors.ended_background, colors.ended_text, colors.selection_outline};
}

static auto message_colors(const color_style& colors, message_kind kind) -> std::pair<optional_color, optional_color>
{
    const auto& message = colors.messages.at(std::to_underlying(kind));
    return {message.background, message.icon_color};
}

static void expect_light_colors(const style_settings& settings)
{
    const auto colors = choose_style(settings).colors;
    EXPECT_EQ(colors.mode, color_mode::light);
    EXPECT_EQ((std::pair{colors.background, colors.foreground}), (std::pair{std::nullopt, std::nullopt}));
    EXPECT_EQ(row_colors_of(colors), (row_colors{0xDDF4DD, 0xFAE2E2, 0x5F5F5F, 0x767676}));
    EXPECT_EQ(message_colors(colors, message_kind::degraded), (std::pair{0xFFF4CEU, 0x9D5D00U}));
    EXPECT_EQ(message_colors(colors, message_kind::failed), (std::pair{0xFDE7E9U, 0xC42B1CU}));
    EXPECT_EQ(message_colors(colors, message_kind::recovered), (std::pair{0xDFF6DDU, 0x0F7B0FU}));
}

TEST(window_style, uses_the_chosen_light_colors_without_the_dark_setting_or_theme)
{
    expect_light_colors({});
    expect_light_colors({.mode = color_mode::light, .has_dark_theme = true});
    expect_light_colors({.mode = color_mode::dark, .has_dark_theme = false});
}

TEST(window_style, uses_the_chosen_dark_colors_with_the_dark_setting_and_theme)
{
    const auto colors = choose_style({.mode = color_mode::dark, .has_dark_theme = true}).colors;
    EXPECT_EQ(colors.mode, color_mode::dark);
    EXPECT_EQ((std::pair{colors.background, colors.foreground}), (std::pair{0x202020U, 0xFFFFFFU}));
    EXPECT_EQ(row_colors_of(colors), (row_colors{0x1E4226, 0x4C2629, 0xB8B8B8, 0x9A9A9A}));
    EXPECT_EQ(message_colors(colors, message_kind::degraded), (std::pair{0x433519U, 0xFCE100U}));
    EXPECT_EQ(message_colors(colors, message_kind::failed), (std::pair{0x442726U, 0xFF99A4U}));
    EXPECT_EQ(message_colors(colors, message_kind::recovered), (std::pair{0x2B3D1BU, 0x6CCB5FU}));
}

static void expect_system_colors(const style_settings& settings)
{
    const auto colors = choose_style(settings).colors;
    EXPECT_EQ(colors.mode, color_mode::contrast);
    EXPECT_EQ((std::pair{colors.background, colors.foreground}), (std::pair{std::nullopt, std::nullopt}));
    EXPECT_EQ(row_colors_of(colors), row_colors{});
    for (const auto& message : colors.messages)
    {
        EXPECT_EQ((std::pair{message.background, message.icon_color}), (std::pair{std::nullopt, std::nullopt}));
    }
}

TEST(window_style, uses_only_system_colors_with_a_contrast_theme)
{
    expect_system_colors({.mode = color_mode::contrast, .has_dark_theme = false});
    expect_system_colors({.mode = color_mode::contrast, .has_dark_theme = true});
}

TEST(window_style, colors_a_stop_like_a_failure)
{
    for (const auto mode : {color_mode::light, color_mode::dark})
    {
        const auto colors = choose_style({.mode = mode, .has_dark_theme = true}).colors;
        EXPECT_EQ(message_colors(colors, message_kind::stopped), message_colors(colors, message_kind::failed));
    }
}

TEST(window_style, changes_only_colors_with_the_color_setting)
{
    const auto sizes_and_icons = [](color_mode mode) {
        const auto style =
            choose_style({.display_dpi = 144, .text_percent = 150, .mode = mode, .has_dark_theme = true});
        return std::tuple{style.text.size, style.button_height, style.column_widths, style.window_width,
                          style.colors.messages | std::views::transform(&message_style::icon) |
                              std::ranges::to<std::vector>()};
    };
    const auto light = sizes_and_icons(color_mode::light);
    EXPECT_EQ(sizes_and_icons(color_mode::dark), light);
    EXPECT_EQ(sizes_and_icons(color_mode::contrast), light);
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
    EXPECT_EQ((std::pair{style.filter_box_width, style.filter_box_height}), (std::pair{300, 35}));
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
    EXPECT_EQ((std::pair{style.filter_box_width, style.filter_box_height}), (std::pair{900, 92}));
    EXPECT_EQ(style.icons.size, 40);
    EXPECT_EQ(style.message_margin, 32);
    EXPECT_EQ(style.message_gap, 24);
    EXPECT_EQ(style.message_padding, 24);
    EXPECT_EQ(style.status_line_height, 95);
    EXPECT_EQ(style.column_widths, (std::array{1800, 432, 360, 630, 630}));
    EXPECT_EQ(style.window_width, 1800);
    EXPECT_EQ(style.window_height, 1520);
}

// The left edge, the top edge, the width and the height.
static auto numbers_of(const control_area& area) -> std::array<int, 4>
{
    return {area.left, area.top, area.width, area.height};
}

TEST(window_style, puts_the_table_between_the_command_bar_and_the_status_line)
{
    const auto layout = arrange_controls(choose_style({}), {.width = 900, .height = 700},
                                         {.status_line = 22, .message_text = std::nullopt});
    EXPECT_EQ(numbers_of(layout.pause_button), (std::array{4, 4, 96, 32}));
    EXPECT_EQ(numbers_of(layout.interval_button), (std::array{108, 4, 180, 32}));
    EXPECT_EQ(numbers_of(layout.filter_box), (std::array{296, 7, 200, 25}));
    EXPECT_EQ(numbers_of(layout.table), (std::array{0, 40, 900, 638}));
    EXPECT_EQ(numbers_of(layout.message_bar), (std::array{0, 678, 900, 0}));
}

TEST(window_style, puts_the_message_bar_between_the_table_and_the_status_line)
{
    const auto style = choose_style({});
    // The icon is higher than one line of text.
    const auto one_line =
        arrange_controls(style, {.width = 900, .height = 700}, {.status_line = 22, .message_text = 18});
    EXPECT_EQ(numbers_of(one_line.table), (std::array{0, 40, 900, 594}));
    EXPECT_EQ(numbers_of(one_line.message_bar), (std::array{0, 634, 900, 44}));
    const auto two_lines =
        arrange_controls(style, {.width = 900, .height = 700}, {.status_line = 22, .message_text = 36});
    EXPECT_EQ(numbers_of(two_lines.table), (std::array{0, 40, 900, 578}));
    EXPECT_EQ(numbers_of(two_lines.message_bar), (std::array{0, 618, 900, 60}));
}

TEST(window_style, gives_a_long_message_in_a_small_window_only_the_space_of_the_table)
{
    const auto layout =
        arrange_controls(choose_style({}), {.width = 292, .height = 200}, {.status_line = 22, .message_text = 180});
    EXPECT_EQ(numbers_of(layout.table), (std::array{0, 40, 292, 0}));
    EXPECT_EQ(numbers_of(layout.message_bar), (std::array{0, 40, 292, 138}));
}

TEST(window_style, keeps_room_for_the_command_bar_some_rows_and_a_line_of_a_message)
{
    const auto [width, height] =
        smallest_client_area(choose_style({}), {.status_line = 22, .message_text = 18, .table_rows = 110});
    EXPECT_EQ((std::pair{width, height}), (std::pair{500, 216}));
    const auto [large_width, large_height] =
        smallest_client_area(choose_style({.display_dpi = 192, .text_percent = 225}),
                             {.status_line = 95, .message_text = 85, .table_rows = 300});
    EXPECT_EQ((std::pair{large_width, large_height}), (std::pair{2250, 708}));
}

TEST(window_style, keeps_the_filter_box_inside_the_smallest_window)
{
    const auto scales = {96U, 144U, 192U};
    const auto text_sizes = {100U, 150U, 225U};
    for (const auto [dpi, percent] : std::views::cartesian_product(scales, text_sizes))
    {
        const auto style = choose_style({.display_dpi = dpi, .text_percent = percent});
        const auto smallest = smallest_client_area(style, {});
        const auto box = arrange_controls(style, smallest, {}).filter_box;
        EXPECT_EQ(smallest.width - box.left - box.width, style.button_margin) << dpi << ' ' << percent;
    }
}

TEST(window_style, shows_the_measured_rows_at_the_smallest_size)
{
    const auto style = choose_style({});
    const measured_heights heights{.status_line = 22, .message_text = 18, .table_rows = 110};
    const auto layout = arrange_controls(style, smallest_client_area(style, heights), heights);
    EXPECT_EQ(numbers_of(layout.table), (std::array{0, 40, 500, 110}));
    EXPECT_EQ(numbers_of(layout.message_bar), (std::array{0, 150, 500, 44}));
}

TEST(window_style, centers_the_icon_of_a_message_on_its_first_line)
{
    const auto style = choose_style({});
    EXPECT_EQ(message_text_width(style, 900), 836);
    const auto [icon, text] = arrange_message(style, {.width = 900, .height = 60}, 18);
    EXPECT_EQ(numbers_of(icon), (std::array{16, 12, 32, 20}));
    EXPECT_EQ(numbers_of(text), (std::array{48, 13, 836, 47}));
    // The text is higher than the icon.
    const auto large = choose_style({.display_dpi = 192, .text_percent = 225});
    EXPECT_EQ(message_text_width(large, 1800), 1672);
    const auto [large_icon, large_text] = arrange_message(large, {.width = 1800, .height = 133}, 85);
    EXPECT_EQ(numbers_of(large_icon), (std::array{32, 24, 64, 85}));
    EXPECT_EQ(numbers_of(large_text), (std::array{96, 24, 1672, 109}));
}

using text_and_background = std::pair<row_color, row_color>;
using colors_of_marks = std::array<text_and_background, 4>;

// Of a row without a mark, a new one, one with unknown continuity and an ended one.
static auto colors_of_rows(const style_settings& settings, bool is_highlighted) -> colors_of_marks
{
    using enum process_mark;
    const auto look = [colors = choose_style(settings).colors, is_highlighted](process_mark mark) {
        const auto [text, background] = choose_row_style(colors, mark, is_highlighted);
        return text_and_background{text, background};
    };
    return {look(none), look(arrived), look(unknown_continuity), look(ended)};
}

// Windows draws the highlight over the background.
TEST(window_style, colors_light_rows_by_their_mark_even_if_highlighted)
{
    using enum system_color;
    const colors_of_marks expected{
        {{window_text, window}, {window_text, 0xDDF4DDU}, {window_text, window}, {0x5F5F5FU, 0xFAE2E2U}}};
    EXPECT_EQ(colors_of_rows({}, false), expected);
    EXPECT_EQ(colors_of_rows({}, true), expected);
}

TEST(window_style, colors_dark_rows_by_their_mark_even_if_highlighted)
{
    const style_settings settings{.mode = color_mode::dark, .has_dark_theme = true};
    const colors_of_marks expected{
        {{0xFFFFFFU, 0x202020U}, {0xFFFFFFU, 0x1E4226U}, {0xFFFFFFU, 0x202020U}, {0xB8B8B8U, 0x4C2629U}}};
    EXPECT_EQ(colors_of_rows(settings, false), expected);
    EXPECT_EQ(colors_of_rows(settings, true), expected);
}

TEST(window_style, colors_contrast_rows_only_by_their_highlight)
{
    using enum system_color;
    const style_settings settings{.mode = color_mode::contrast};
    colors_of_marks expected;
    expected.fill({window_text, window});
    EXPECT_EQ(colors_of_rows(settings, false), expected);
    expected.fill({highlight_text, highlight});
    EXPECT_EQ(colors_of_rows(settings, true), expected);
}
