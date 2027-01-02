#pragma once
// PROTOTYPE for https://github.com/almeidajr/ProcessScope/issues/241. Throw away.
// Three ways to draw the rows of the real table. F8 switches, F7 makes the rows taller.
// PROTOTYPE_ROWS=A, B or C chooses the first one.
#include "monitoring_view.h"
#include "window_style.h"
#include <Windows.h>

#include <CommCtrl.h>
#include <optional>

enum class rows_variant : int
{
    windows, // A: Windows draws the rows, as on main.
    ours,    // B: we draw the whole row and its text.
    mixed    // C: we draw the background, Windows draws the text.
};

inline constexpr UINT choose_rows = WM_APP + 100;

auto current_rows() -> rows_variant;
void set_rows(rows_variant next);
auto rows_name() -> const wchar_t*;

// Nothing if Windows draws the rows.
auto draw_prototype_row(const monitoring_view& view, const window_style& style, NMLVCUSTOMDRAW& drawing, HFONT text,
                        HFONT numbers) -> std::optional<LRESULT>;
void toggle_tall_rows();
// After a change of the variant, the height or the style.
void shape_rows(HWND table, const window_style* style);
