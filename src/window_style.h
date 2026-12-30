#pragma once
#include "monitoring_view.h"
#include <array>
#include <cstdint>
#include <string_view>

// 100% display scaling.
inline constexpr unsigned base_dpi = 96;
inline constexpr unsigned base_text_percent = 100;

// The Windows settings that decide how the window looks.
struct style_settings
{
    unsigned display_dpi = base_dpi;
    unsigned text_percent = base_text_percent;
};

struct font_style
{
    std::string_view family;
    int size = 0;
};

// Sizes in pixels, and colors as 0xRRGGBB.
struct window_style
{
    font_style text;
    font_style numbers;
    int button_height = 0;
    // On each side of a button.
    int button_margin = 0;
    int pause_button_width = 0;
    int interval_button_width = 0;
    int status_line_height = 0;
    // The default widths, indexed by table_column.
    std::array<int, table_headings.size()> column_widths{};
    int window_width = 0;
    int window_height = 0;
    std::uint32_t arrived_background = 0;
    std::uint32_t ended_background = 0;
    std::uint32_t ended_text = 0;
};

auto choose_style(const style_settings& settings) -> window_style;
