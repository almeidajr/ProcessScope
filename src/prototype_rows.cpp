// PROTOTYPE for https://github.com/almeidajr/ProcessScope/issues/241. Throw away.
#include "prototype_rows.h"
#include "system_theme.h"
#include "window_helpers.h"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <objidl.h>
#include <wil/resource.h>
namespace Gdiplus
{
using std::max;
using std::min;
} // namespace Gdiplus
#include <gdiplus.h>
#pragma comment(lib, "gdiplus")

static auto first_rows() -> rows_variant
{
    wchar_t text[8]{};
    GetEnvironmentVariableW(L"PROTOTYPE_ROWS", text, 8);
    return text[0] == L'B' ? rows_variant::ours : text[0] == L'C' ? rows_variant::mixed : rows_variant::windows;
}

static rows_variant shown = first_rows();

auto current_rows() -> rows_variant
{
    return shown;
}

void set_rows(rows_variant next)
{
    shown = next;
}

auto rows_name() -> const wchar_t*
{
    return shown == rows_variant::windows ? L"A: Windows draws the rows"
           : shown == rows_variant::ours  ? L"B: we draw the rows"
                                          : L"C: we draw the background, Windows the text";
}

// ---- Needed by B and C: the plate, the indicator and their colors.

static auto blend(COLORREF below, int above, int percent) -> COLORREF
{
    const auto mix = [=](int channel) { return ((channel * (100 - percent)) + (above * percent) + 50) / 100; };
    return RGB(mix(GetRValue(below)), mix(GetGValue(below)), mix(GetBValue(below)));
}

static auto solid(COLORREF color) -> Gdiplus::Color
{
    return {GetRValue(color), GetGValue(color), GetBValue(color)};
}

static void round_rect(Gdiplus::GraphicsPath& path, Gdiplus::RectF area, float radius)
{
    const auto size = radius * 2;
    path.AddArc(area.X, area.Y, size, size, 180, 90);
    path.AddArc(area.GetRight() - size, area.Y, size, size, 270, 90);
    path.AddArc(area.GetRight() - size, area.GetBottom() - size, size, size, 0, 90);
    path.AddArc(area.X, area.GetBottom() - size, size, size, 90, 90);
    path.CloseFigure();
}

static void fill_round(Gdiplus::Graphics& canvas, Gdiplus::RectF area, float radius, COLORREF color)
{
    Gdiplus::GraphicsPath path;
    round_rect(path, area, radius);
    const Gdiplus::SolidBrush brush{solid(color)};
    canvas.FillPath(&brush, &path);
}

struct row_state
{
    bool is_selected;
    bool is_hot;
    bool has_focus;
};

static auto state_of(HWND table, WPARAM row) -> row_state
{
    return {.is_selected = SendMessageW(table, LVM_GETITEMSTATE, row, LVIS_SELECTED) != 0,
            .is_hot = SendMessageW(table, LVM_GETHOTITEM, 0, 0) == static_cast<LRESULT>(row),
            .has_focus = GetFocus() == table};
}

static auto item_area(HWND table, WPARAM row, int part) -> RECT
{
    RECT area{};
    area.left = part;
    SendMessageW(table, LVM_GETITEMRECT, row, std::bit_cast<LPARAM>(&area));
    return area;
}

static void draw_plate(const window_style& style, const NMCUSTOMDRAW& drawing, process_mark mark, row_state state)
{
    static const auto token = [] {
        ULONG_PTR started = 0;
        const Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&started, &input, nullptr);
        return started;
    }();
    static_cast<void>(token);
    auto* const table = drawing.hdr.hwndFrom;
    const bool is_dark = style.colors.mode == color_mode::dark;
    const auto row = item_area(table, drawing.dwItemSpec, LVIR_BOUNDS);
    if (shown == rows_variant::mixed && state.is_hot)
    {
        // Covers the hover color of the theme. Elsewhere, the column lines of the theme stay visible.
        FillRect(drawing.hdc, &row, brush_for(drawing.hdc, background_of(style)));
    }
    auto color = background_of(style);
    if (mark != process_mark::none)
    {
        color = background_or_system(mark == process_mark::ended ? style.colors.ended_background
                                                                 : style.colors.arrived_background);
    }
    const int strength = (state.is_selected ? (is_dark ? 10 : 7) : 0) + (state.is_hot ? (is_dark ? 6 : 4) : 0);
    if (strength == 0 && mark == process_mark::none)
    {
        return;
    }
    color = blend(color, is_dark ? 255 : 0, strength);
    const auto scale = static_cast<float>(style.icons.size) / 20;
    Gdiplus::Graphics canvas{drawing.hdc};
    canvas.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    canvas.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    const auto side = std::round(4 * scale);
    const Gdiplus::RectF plate{static_cast<float>(row.left) + side, static_cast<float>(row.top) + 1,
                               static_cast<float>(row.right - row.left) - (2 * side),
                               static_cast<float>(row.bottom - row.top) - 2};
    fill_round(canvas, plate, 4 * scale, color);
    if (state.is_selected)
    {
        const auto height = std::round(plate.Height * 0.6F);
        const auto accent = state.has_focus ? to_colorref(accent_color(is_dark))
                                            : foreground_or_system(style.colors.selection_outline);
        fill_round(canvas, {plate.X, plate.Y + ((plate.Height - height) / 2), 3 * scale, height}, 1.5F * scale,
                   accent);
    }
}

static void draw_focus_ring(const window_style& style, const NMCUSTOMDRAW& drawing)
{
    auto* const table = drawing.hdr.hwndFrom;
    const bool is_focused = SendMessageW(table, LVM_GETITEMSTATE, drawing.dwItemSpec, LVIS_FOCUSED) != 0;
    if (!is_focused || GetFocus() != table || (SendMessageW(table, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS) != 0)
    {
        return;
    }
    const auto scale = static_cast<float>(style.icons.size) / 20;
    const auto row = item_area(table, drawing.dwItemSpec, LVIR_BOUNDS);
    Gdiplus::Graphics canvas{drawing.hdc};
    canvas.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const auto side = std::round(4 * scale);
    Gdiplus::GraphicsPath path;
    round_rect(path,
               {static_cast<float>(row.left) + side, static_cast<float>(row.top) + 1,
                static_cast<float>(row.right - row.left) - (2 * side) - 1,
                static_cast<float>(row.bottom - row.top) - 3},
               4 * scale);
    const Gdiplus::Pen pen{solid(text_color_of(style)), 2 * scale};
    canvas.DrawPath(&pen, &path);
}

// ---- Needed only by B: what Windows otherwise does.

static void draw_texts(const monitoring_view& view, const NMCUSTOMDRAW& drawing, COLORREF color, HFONT text,
                       HFONT numbers)
{
    auto* const table = drawing.hdr.hwndFrom;
    SetBkMode(drawing.hdc, TRANSPARENT);
    SetTextColor(drawing.hdc, color);
    const auto& cells = view.row_at(drawing.dwItemSpec).cells;
    for (std::size_t column = 0; column < cells.size(); ++column)
    {
        RECT area{.left = LVIR_LABEL, .top = static_cast<LONG>(column), .right = 0, .bottom = 0};
        SendMessageW(table, LVM_GETSUBITEMRECT, drawing.dwItemSpec, std::bit_cast<LPARAM>(&area));
        // Found by comparing pictures. The list view does not tell its own space around the text.
        area.left += column == 0 ? 2 : 6;
        area.right -= column == 0 ? 2 : 8;
        if (RectVisible(drawing.hdc, &area) == FALSE)
        {
            continue;
        }
        SelectObject(drawing.hdc, static_cast<table_column>(column) == table_column::name ? text : numbers);
        const auto shown_text = to_utf16(cells.at(column));
        DrawTextW(drawing.hdc, shown_text.c_str(), static_cast<int>(shown_text.size()), &area,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS |
                      (table_headings.at(column).is_right_aligned ? DT_RIGHT : DT_LEFT));
    }
}

auto draw_prototype_row(const monitoring_view& view, const window_style& style, NMLVCUSTOMDRAW& drawing, HFONT text,
                        HFONT numbers) -> std::optional<LRESULT>
{
    auto& item = drawing.nmcd;
    // Contrast themes go back to Windows.
    if (shown == rows_variant::windows || style.colors.mode == color_mode::contrast ||
        item.dwItemSpec >= view.rows().size())
    {
        return std::nullopt;
    }
    const auto mark = view.row_at(item.dwItemSpec).mark;
    const auto state = state_of(item.hdr.hwndFrom, item.dwItemSpec);
    // The gray of an ended row is too faint on the darker plate of a selected one.
    const auto color = mark == process_mark::ended && !state.is_selected ? foreground_or_system(style.colors.ended_text)
                                                   : text_color_of(style);
    switch (item.dwDrawStage)
    {
    case CDDS_ITEMPREPAINT:
        if (shown == rows_variant::ours)
        {
            draw_plate(style, item, mark, state);
            draw_texts(view, item, color, text, numbers);
            draw_focus_ring(style, item);
            return CDRF_SKIPDEFAULT;
        }
        item.uItemState &= ~UINT{CDIS_SELECTED | CDIS_HOT | CDIS_FOCUS};
        drawing.clrText = color;
        drawing.clrTextBk = CLR_NONE;
        return CDRF_NOTIFYSUBITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    case CDDS_ITEMPOSTPAINT:
        draw_focus_ring(style, item);
        return CDRF_DODEFAULT;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM:
        // The theme has drawn its own hover color by now, and this covers it.
        if (drawing.iSubItem == 0)
        {
            draw_plate(style, item, mark, state);
        }
        drawing.clrText = color;
        drawing.clrTextBk = CLR_NONE;
        SelectObject(item.hdc, static_cast<table_column>(drawing.iSubItem) == table_column::name ? text : numbers);
        return CDRF_NEWFONT;
    default:
        return std::nullopt;
    }
}

static bool is_tall = false;
static int percent = 100;

void toggle_tall_rows()
{
    is_tall = !is_tall;
}

void shape_rows(HWND table, const window_style* style)
{
    percent = style != nullptr ? style->icons.size * 5 : percent;
    // The list view indents the name by the width of the images and makes the rows as tall as they are.
    const int indent = shown == rows_variant::windows ? 1 : 6;
    const int height = is_tall ? 31 : 1;
    auto* const images = ImageList_Create(indent * percent / 100, height * percent / 100, ILC_COLOR32, 0, 0);
    // The list view destroys only its last one.
    ImageList_Destroy(std::bit_cast<HIMAGELIST>(
        SendMessageW(table, LVM_SETIMAGELIST, LVSIL_SMALL, std::bit_cast<LPARAM>(images))));
    // Otherwise the rows never get lower again.
    SendMessageW(table, WM_SETFONT, static_cast<WPARAM>(SendMessageW(table, WM_GETFONT, 0, 0)), TRUE);
}
