#include "window_style.h"
#include "monitoring_view.h"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>

static constexpr std::string_view warning_icon = "\u{e7ba}";
static constexpr std::string_view error_icon = "\u{ea39}";
static constexpr std::string_view completed_icon = "\u{e930}";

static constexpr color_style light{
    .mode = color_mode::light,
    .background = std::nullopt,
    .foreground = std::nullopt,
    .arrived_background = 0xDDF4DD,
    .ended_background = 0xFAE2E2,
    .ended_text = 0x5F5F5F,
    .selection_outline = 0x767676,
    .messages = {{{.icon = warning_icon, .icon_color = 0x9D5D00, .background = 0xFFF4CE},
                  {.icon = error_icon, .icon_color = 0xC42B1C, .background = 0xFDE7E9},
                  {.icon = completed_icon, .icon_color = 0x0F7B0F, .background = 0xDFF6DD},
                  {.icon = error_icon, .icon_color = 0xC42B1C, .background = 0xFDE7E9}}}};

static constexpr color_style dark{
    .mode = color_mode::dark,
    .background = 0x202020,
    .foreground = 0xFFFFFF,
    .arrived_background = 0x1E4226,
    .ended_background = 0x4C2629,
    .ended_text = 0xB8B8B8,
    .selection_outline = 0x9A9A9A,
    .messages = {{{.icon = warning_icon, .icon_color = 0xFCE100, .background = 0x433519},
                  {.icon = error_icon, .icon_color = 0xFF99A4, .background = 0x442726},
                  {.icon = completed_icon, .icon_color = 0x6CCB5F, .background = 0x2B3D1B},
                  {.icon = error_icon, .icon_color = 0xFF99A4, .background = 0x442726}}}};

static constexpr color_style contrast{
    .mode = color_mode::contrast,
    .background = std::nullopt,
    .foreground = std::nullopt,
    .arrived_background = std::nullopt,
    .ended_background = std::nullopt,
    .ended_text = std::nullopt,
    .selection_outline = std::nullopt,
    .messages = {{{.icon = warning_icon, .icon_color = std::nullopt, .background = std::nullopt},
                  {.icon = error_icon, .icon_color = std::nullopt, .background = std::nullopt},
                  {.icon = completed_icon, .icon_color = std::nullopt, .background = std::nullopt},
                  {.icon = error_icon, .icon_color = std::nullopt, .background = std::nullopt}}}};

static auto choose_colors(const style_settings& settings) -> const color_style&
{
    if (settings.mode == color_mode::contrast)
    {
        return contrast;
    }
    return settings.mode == color_mode::dark && settings.has_dark_theme ? dark : light;
}

// The sizes at 100% display scaling and text size.
static constexpr window_style base{
    .text = {.family = "Segoe UI Variable Text", .size = 14},
    // The digits of the text font have different widths.
    .numbers = {.family = "Cascadia Code", .size = 14},
    .icons = {.family = "Segoe Fluent Icons", .size = 20},
    .button_height = 32,
    .button_margin = 4,
    // Fits the longest text of each button.
    .pause_button_width = 96,
    .interval_button_width = 180,
    // Fits its hint, also with a shortcut.
    .filter_box_width = 200,
    // Fits one line of text and the border.
    .filter_box_height = 25,
    .message_margin = 16,
    .message_gap = 12,
    .message_padding = 12,
    .status_line_height = 21,
    // Fits a long name with "(new)", the largest PID, and the headings of the measurements.
    .column_widths = {400, 96, 80, 140, 140},
    .window_width = 900,
    .window_height = 760,
    .colors = light,
};

auto choose_style(const style_settings& settings) -> window_style
{
    // The product is rounded only once, half up.
    const auto scaled = [dpi = settings.display_dpi](int size, unsigned percent) {
        constexpr auto unit = base_dpi * base_text_percent;
        return static_cast<int>(((static_cast<unsigned>(size) * dpi * percent) + (unit / 2)) / unit);
    };
    const auto scaled_text = [&scaled, percent = settings.text_percent](int size) { return scaled(size, percent); };
    auto style = base;
    style.colors = choose_colors(settings);
    style.text.size = scaled_text(base.text.size);
    style.numbers.size = scaled_text(base.numbers.size);
    style.button_height = scaled_text(base.button_height);
    style.button_margin = scaled_text(base.button_margin);
    style.pause_button_width = scaled_text(base.pause_button_width);
    style.interval_button_width = scaled_text(base.interval_button_width);
    style.filter_box_width = scaled_text(base.filter_box_width);
    // Twice 2 pixels of border and 1 of space, at every scale. The box does not center its text by itself.
    constexpr int filter_box_border = 6;
    style.filter_box_height = scaled_text(base.filter_box_height - filter_box_border) + filter_box_border;
    style.status_line_height = scaled_text(base.status_line_height);
    for (auto& width : style.column_widths)
    {
        width = scaled_text(width);
    }
    for (auto* const size : {&style.icons.size, &style.message_margin, &style.message_gap, &style.message_padding})
    {
        *size = scaled(*size, base_text_percent);
    }
    style.window_width = scaled(base.window_width, base_text_percent);
    style.window_height = scaled(base.window_height, base_text_percent);
    return style;
}

static auto command_bar_height(const window_style& style) -> int
{
    return style.button_height + (2 * style.button_margin);
}

static auto interval_button_left(const window_style& style) -> int
{
    return style.pause_button_width + (3 * style.button_margin);
}

static auto filter_box_left(const window_style& style) -> int
{
    return interval_button_left(style) + style.interval_button_width + (2 * style.button_margin);
}

static auto message_bar_height(const window_style& style, std::optional<int> text) -> int
{
    return text.has_value() ? (2 * style.message_padding) + std::max(style.icons.size, *text) : 0;
}

auto arrange_controls(const window_style& style, area_size client, const measured_heights& heights) -> window_layout
{
    const auto margin = style.button_margin;
    const auto top = command_bar_height(style);
    const auto height = client.height - top - heights.status_line;
    // A long message in a small window can need more than the space of the table.
    const auto bar_height = std::min(message_bar_height(style, heights.message_text), height);
    const auto table_height = height - bar_height;
    return {.pause_button = {.left = margin,
                             .top = margin,
                             .width = style.pause_button_width,
                             .height = style.button_height},
            .interval_button = {.left = interval_button_left(style),
                                .top = margin,
                                .width = style.interval_button_width,
                                .height = style.button_height},
            .filter_box = {.left = filter_box_left(style),
                           .top = margin + ((style.button_height - style.filter_box_height) / 2),
                           .width = style.filter_box_width,
                           .height = style.filter_box_height},
            .table = {.left = 0, .top = top, .width = client.width, .height = table_height},
            .message_bar = {.left = 0, .top = top + table_height, .width = client.width, .height = bar_height}};
}

auto smallest_client_area(const window_style& style, const measured_heights& heights) -> area_size
{
    return {.width = filter_box_left(style) + style.filter_box_width + style.button_margin,
            .height = command_bar_height(style) + heights.table_rows + message_bar_height(style, heights.message_text) +
                      heights.status_line};
}

static auto message_text_left(const window_style& style) -> int
{
    return style.message_margin + style.icons.size + style.message_gap;
}

auto message_text_width(const window_style& style, int client_width) -> int
{
    return client_width - message_text_left(style) - style.message_margin;
}

auto arrange_message(const window_style& style, area_size bar, int line_height) -> message_layout
{
    const auto left = message_text_left(style);
    const auto first_row = std::max(style.icons.size, line_height);
    const auto top = style.message_padding + ((first_row - line_height) / 2);
    return {
        .icon = {.left = style.message_margin,
                 .top = style.message_padding,
                 .width = left - style.message_margin,
                 .height = first_row},
        .text = {.left = left, .top = top, .width = message_text_width(style, bar.width), .height = bar.height - top}};
}

static auto color_or(std::optional<std::uint32_t> color, system_color otherwise) -> row_color
{
    return color.has_value() ? row_color{*color} : row_color{otherwise};
}

auto choose_row_style(const color_style& colors, process_mark mark, bool is_highlighted) -> row_style
{
    using enum system_color;
    // In the other modes, Windows draws the highlight over the background.
    if (is_highlighted && colors.mode == color_mode::contrast)
    {
        return {.text = highlight_text, .background = highlight};
    }
    if (mark == process_mark::ended)
    {
        return {.text = color_or(colors.ended_text, window_text),
                .background = color_or(colors.ended_background, window)};
    }
    return {.text = color_or(colors.foreground, window_text),
            .background =
                color_or(mark == process_mark::arrived ? colors.arrived_background : colors.background, window)};
}
