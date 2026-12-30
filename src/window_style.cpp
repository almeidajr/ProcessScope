#include "window_style.h"
#include <optional>
#include <string_view>

// Characters of the icon font.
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

// Only system colors.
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
    // The digits of the other font have different widths.
    .numbers = {.family = "Cascadia Code", .size = 14},
    .icons = {.family = "Segoe Fluent Icons", .size = 20},
    .button_height = 32,
    .button_margin = 4,
    // The longest text of each button.
    .pause_button_width = 96,
    .interval_button_width = 180,
    .message_margin = 16,
    .message_gap = 12,
    .message_padding = 12,
    .status_line_height = 21,
    // A long name with "(new)", the largest PID, and the headings of the measurements.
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
