#pragma once
// PROTOTYPE for https://github.com/almeidajr/ProcessScope/issues/233. Throw away.
// Four looks of the real window. The keys are listed in prototype_title.
#include "monitoring_view.h"
#include "window_style.h"
#include <Windows.h>

#include <CommCtrl.h>
#include <optional>
#include <string>

enum class look : int
{
    current = 1, // As on main.
    documented,  // Only what Microsoft documents for Win32. In dark mode, the scroll bar and menus stay light.
    themed,      // The theme draws everything, with better names and new sizes.
    fluent       // Like themed, but we draw the background of rows, the headings, the buttons and the filter box.
};

struct prototype_state
{
    look shown = look::fluent;
    int row_height = 32;
    std::optional<bool> has_red_ended_rows; // By default not in the fluent look.
    bool has_strong_outlines = true;        // At least 3:1, as PRODUCT.md will ask for.
    std::optional<color_mode> mode;
    std::optional<unsigned> text_percent;
};

extern prototype_state proto;

inline constexpr UINT apply_prototype = WM_APP + 100;
inline constexpr WORD clear_filter_command = 141;

// Whether the key belongs to the prototype.
auto change_prototype(WPARAM key) -> bool;
auto prototype_title() -> std::wstring;
auto is_drawn_by_us() -> bool;

// Replaces choose_style, and keeps the result for everything below.
auto prototype_style(style_settings& settings) -> window_style;
auto prototype_layout(window_layout layout) -> window_layout;

auto bar_background() -> COLORREF;
auto box_background(HWND box) -> COLORREF;

// The clear button must exist before the filter box, to lie above it.
auto create_clear_button(HWND window) -> HWND;
void connect_prototype(HWND box, HWND clear, HWND table, HWND status_line);
void theme_prototype(HWND pause, HWND interval, HWND box, HWND table, HWND status_line);
void place_prototype(HWND box, HWND clear);
void show_clear_button(HWND box, HWND clear);

void shape_rows(HWND table);
// These return nothing if Windows or the code of main does the work.
auto draw_prototype_row(const monitoring_view& view, NMLVCUSTOMDRAW& drawing, HFONT text, HFONT numbers)
    -> std::optional<LRESULT>;
auto draw_prototype_header(const NMCUSTOMDRAW& drawing) -> std::optional<LRESULT>;
auto draw_prototype_button(LPARAM lparam) -> std::optional<LRESULT>;
auto answer_empty_table(LPARAM lparam) -> std::optional<LRESULT>;
