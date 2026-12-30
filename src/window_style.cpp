#include "window_style.h"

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
    .arrived_background = 0xDDF4DD,
    .ended_background = 0xFAE2E2,
    .ended_text = 0x5F5F5F,
    // Warning, ErrorBadge, Completed and ErrorBadge.
    .messages = {{{.icon = "\u{e7ba}", .icon_color = 0x9D5D00, .background = 0xFFF4CE},
                  {.icon = "\u{ea39}", .icon_color = 0xC42B1C, .background = 0xFDE7E9},
                  {.icon = "\u{e930}", .icon_color = 0x0F7B0F, .background = 0xDFF6DD},
                  {.icon = "\u{ea39}", .icon_color = 0xC42B1C, .background = 0xFDE7E9}}}};

auto choose_style(const style_settings& settings) -> window_style
{
    // The product is rounded only once, half up.
    const auto scaled = [dpi = settings.display_dpi](int size, unsigned percent) {
        constexpr auto unit = base_dpi * base_text_percent;
        return static_cast<int>(((static_cast<unsigned>(size) * dpi * percent) + (unit / 2)) / unit);
    };
    const auto scaled_text = [&scaled, percent = settings.text_percent](int size) { return scaled(size, percent); };
    auto style = base;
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
