#pragma once
#include "monitoring_view.h"
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

// 100% display scaling.
inline constexpr unsigned base_dpi = 96;
inline constexpr unsigned base_text_percent = 100;

// The Windows settings that decide how the window looks.
struct style_settings
{
    unsigned display_dpi = base_dpi;
    unsigned text_percent = base_text_percent;
    bool is_dark = false;
    // Whether Windows has the theme that a dark window needs. Without it, the window stays light.
    bool has_dark_theme = false;
};

struct font_style
{
    std::string_view family;
    int size = 0;
};

struct message_style
{
    // A character of the icon font.
    std::string_view icon;
    std::uint32_t icon_color = 0;
    std::uint32_t background = 0;
};

// Colors as 0xRRGGBB.
struct color_style
{
    bool is_dark = false;
    // The system colors of a window if empty.
    std::optional<std::uint32_t> background;
    std::optional<std::uint32_t> foreground;
    std::uint32_t arrived_background = 0;
    std::uint32_t ended_background = 0;
    std::uint32_t ended_text = 0;
    // Around the selected row while the table does not have the focus.
    std::uint32_t selection_outline = 0;
    // Indexed by message_kind.
    std::array<message_style, 4> messages{};
};

// Sizes in pixels.
struct window_style
{
    font_style text;
    font_style numbers;
    font_style icons;
    int button_height = 0;
    // On each side of a button.
    int button_margin = 0;
    int pause_button_width = 0;
    int interval_button_width = 0;
    // At the left and right of the message bar.
    int message_margin = 0;
    // Between its icon and its text.
    int message_gap = 0;
    // Above and below its text.
    int message_padding = 0;
    int status_line_height = 0;
    // The default widths, indexed by table_column.
    std::array<int, table_headings.size()> column_widths{};
    int window_width = 0;
    int window_height = 0;
    color_style colors;
};

auto choose_style(const style_settings& settings) -> window_style;
