#pragma once
#include "monitoring_view.h"
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <variant>

// 100% display scaling.
inline constexpr unsigned base_dpi = 96;
inline constexpr unsigned base_text_percent = 100;

enum class color_mode : std::uint8_t
{
    light,
    dark,
    contrast
};

struct style_settings
{
    unsigned display_dpi = base_dpi;
    unsigned text_percent = base_text_percent;
    color_mode mode = color_mode::light;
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
    std::optional<std::uint32_t> icon_color;
    std::optional<std::uint32_t> background;
};

// Colors as 0xRRGGBB. An empty one is the system color of a window or its text.
struct color_style
{
    color_mode mode = color_mode::light;
    std::optional<std::uint32_t> background;
    std::optional<std::uint32_t> foreground;
    std::optional<std::uint32_t> arrived_background;
    std::optional<std::uint32_t> ended_background;
    std::optional<std::uint32_t> ended_text;
    // Around the selected row while the table does not have the focus.
    std::optional<std::uint32_t> selection_outline;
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
    int filter_box_width = 0;
    int filter_box_height = 0;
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

struct area_size
{
    int width = 0;
    int height = 0;
};

// Relative to the client area of the window.
struct control_area
{
    int left = 0;
    int top = 0;
    int width = 0;
    int height = 0;
};

// What only the window can measure.
struct measured_heights
{
    int status_line = 0;
    // At message_text_width. Empty without a message.
    std::optional<int> message_text;
    // Only for the smallest size: the header and the rows that must stay visible.
    int table_rows = 0;
};

// The status line places itself.
struct window_layout
{
    control_area pause_button;
    control_area interval_button;
    control_area filter_box;
    control_area table;
    // Without a message, it has no height.
    control_area message_bar;
};

auto arrange_controls(const window_style& style, area_size client, const measured_heights& heights) -> window_layout;

auto smallest_client_area(const window_style& style, const measured_heights& heights) -> area_size;

// The width for the text of a message.
auto message_text_width(const window_style& style, int client_width) -> int;

// Relative to the message bar.
struct message_layout
{
    // Includes the gap before the text.
    control_area icon;
    control_area text;
};

auto arrange_message(const window_style& style, area_size bar, int line_height) -> message_layout;

enum class system_color : std::uint8_t
{
    window,
    window_text,
    highlight,
    highlight_text
};

// 0xRRGGBB, or a system color that the window looks up.
using row_color = std::variant<std::uint32_t, system_color>;

struct row_style
{
    row_color text;
    row_color background;
};

// A highlighted row is selected in a table with the focus.
auto choose_row_style(const color_style& colors, process_mark mark, bool is_highlighted) -> row_style;
