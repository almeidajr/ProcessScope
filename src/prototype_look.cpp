// PROTOTYPE for https://github.com/almeidajr/ProcessScope/issues/233. Throw away.
#include "prototype_look.h"
#include "system_theme.h"
#include "window_helpers.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <format>
#include <objidl.h>
#include <utility>
// Before WIL, which offers its theme handle only then.
#include <Uxtheme.h>
#include <vsstyle.h>
#include <wil/resource.h>
#include <windowsx.h>
namespace Gdiplus
{
using std::max;
using std::min;
} // namespace Gdiplus
#include <gdiplus.h>
#pragma comment(lib, "gdiplus")

static auto variable(const wchar_t* name) -> std::wstring
{
    wchar_t text[16]{};
    GetEnvironmentVariableW(name, text, 16);
    return text;
}

static auto first_state() -> prototype_state
{
    prototype_state state;
    if (const auto chosen = variable(L"PROTOTYPE_LOOK"); !chosen.empty())
    {
        state.shown = static_cast<look>(chosen[0] - L'0');
    }
    return state;
}

prototype_state proto = first_state();
static window_style style;
static float scale = 1;      // Of the display.
static float text_scale = 1; // Of the display and the text.

static auto is_dark() -> bool
{
    return style.colors.mode == color_mode::dark;
}

static auto is_contrast() -> bool
{
    return style.colors.mode == color_mode::contrast;
}

auto is_drawn_by_us() -> bool
{
    return (proto.shown == look::documented || proto.shown == look::fluent) && !is_contrast();
}

static auto has_red_ended_rows() -> bool
{
    return proto.has_red_ended_rows.value_or(proto.shown != look::fluent);
}

auto change_prototype(WPARAM key) -> bool
{
    switch (key)
    {
    case VK_F8:
        proto.shown = static_cast<look>((std::to_underlying(proto.shown) % 4) + 1);
        return true;
    case VK_F7:
        proto.row_height = proto.row_height == 32 ? 24 : 32;
        return true;
    case VK_F6:
        proto.mode = is_dark() ? color_mode::light : color_mode::dark;
        return true;
    case VK_F9:
        proto.has_red_ended_rows = !has_red_ended_rows();
        return true;
    case VK_F4:
        proto.has_strong_outlines = !proto.has_strong_outlines;
        return true;
    case VK_F2:
        proto.text_percent = proto.text_percent.value_or(100) == 100 ? 150 : *proto.text_percent == 150 ? 225 : 100;
        return true;
    default:
        return false;
    }
}

auto prototype_title() -> std::wstring
{
    static constexpr const wchar_t* names[]{L"1 CURRENT", L"2 DOCUMENTED ONLY", L"3 THEME NAMES", L"4 FLUENT"};
    return std::format(L"{} (F8)  |  rows {} (F7)  |  light/dark (F6)  |  ended {} (F9)  |  outlines {} (F4)  |  text (F2)",
                       names[std::to_underlying(proto.shown) - 1],
                       proto.shown == look::current ? 23 : proto.row_height, has_red_ended_rows() ? L"red" : L"plain",
                       is_drawn_by_us() ? proto.has_strong_outlines ? L"strong" : L"faint" : L"of Windows");
}

// ---- Sizes

static auto to_pixels(float size, float factor) -> int
{
    return static_cast<int>(std::lround(size * factor));
}

auto prototype_style(style_settings& settings) -> window_style
{
    settings.mode = proto.mode.value_or(settings.mode);
    settings.text_percent = proto.text_percent.value_or(settings.text_percent);
    style = choose_style(settings);
    scale = static_cast<float>(settings.display_dpi) / 96;
    text_scale = scale * static_cast<float>(settings.text_percent) / 100;
    if (proto.shown != look::current)
    {
        style.button_margin = to_pixels(8, scale);
        style.filter_box_height = style.button_height;
        // For the icon and the clear button.
        style.filter_box_width = to_pixels(260, text_scale);
    }
    if (!has_red_ended_rows())
    {
        style.colors.ended_background = style.colors.background;
    }
    return style;
}

auto prototype_layout(window_layout layout) -> window_layout
{
    if (proto.shown != look::current)
    {
        // main has the double margin between two controls.
        layout.interval_button.left = layout.pause_button.left + layout.pause_button.width + style.button_margin;
        layout.filter_box.left = layout.interval_button.left + layout.interval_button.width + style.button_margin;
    }
    return layout;
}

static auto line_height(HWND control) -> int
{
    const auto canvas = wil::GetDC(control);
    const auto font = wil::SelectObject(canvas.get(), std::bit_cast<HFONT>(SendMessageW(control, WM_GETFONT, 0, 0)));
    TEXTMETRICW metrics{};
    GetTextMetricsW(canvas.get(), &metrics);
    return metrics.tmHeight;
}

// The space around the text grows only with the display, or large text would cost too many rows.
static auto row_height_for(HWND control, int size) -> int
{
    constexpr int line = 19;
    return line_height(control) + to_pixels(static_cast<float>(size - line), scale);
}

// The space that Windows leaves before the name beside the images.
static constexpr int text_start = 16;

void shape_rows(HWND table)
{
    // The list view indents the name by the width of the images and makes the rows one pixel higher than them. Without
    // images, it keeps its last height.
    const int indent = is_drawn_by_us() ? to_pixels(text_start - 6, scale) : 1;
    const int height = proto.shown == look::current ? 1 : row_height_for(table, proto.row_height) - 1;
    auto* const images = ImageList_Create(indent, height, ILC_COLOR32, 0, 0);
    // The list view destroys only its last one.
    ImageList_Destroy(std::bit_cast<HIMAGELIST>(
        SendMessageW(table, LVM_SETIMAGELIST, LVSIL_SMALL, std::bit_cast<LPARAM>(images))));
    // Otherwise the rows never get lower again. Also asks the header for its height.
    SendMessageW(table, WM_SETFONT, static_cast<WPARAM>(SendMessageW(table, WM_GETFONT, 0, 0)), TRUE);
}

static auto CALLBACK raise_header(HWND header, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR /*id*/,
                                  DWORD_PTR /*data*/) noexcept -> LRESULT
{
    const auto result = DefSubclassProc(header, message, wparam, lparam);
    if (message == HDM_LAYOUT && proto.shown != look::current)
    {
        const auto& layout = *std::bit_cast<const HDLAYOUT*>(lparam);
        const int height = row_height_for(header, 32);
        layout.pwpos->cy = height;
        layout.prc->top = layout.pwpos->y + height;
    }
    return result;
}

// ---- Colors and shapes

static auto blend(COLORREF below, int above, int percent) -> COLORREF
{
    const auto mix = [=](int channel) { return ((channel * (100 - percent)) + (above * percent) + 50) / 100; };
    return RGB(mix(GetRValue(below)), mix(GetGValue(below)), mix(GetBValue(below)));
}

static auto ink() -> int
{
    return is_dark() ? 255 : 0;
}

// The light one is close to the title bar.
auto bar_background() -> COLORREF
{
    return is_drawn_by_us() && !is_dark() ? RGB(0xF3, 0xF3, 0xF3) : background_of(style);
}

static auto box_background(bool has_focus) -> COLORREF
{
    if (proto.shown == look::current || !is_dark())
    {
        return background_of(style);
    }
    // The colors of the dark theme.
    return has_focus ? RGB(0x21, 0x21, 0x21) : RGB(0x2C, 0x2C, 0x2C);
}

auto box_background(HWND box) -> COLORREF
{
    return box_background(GetFocus() == box);
}

static auto faint_outline() -> COLORREF
{
    return is_dark() ? RGB(0x3A, 0x3A, 0x3A) : RGB(0xDA, 0xDA, 0xDA);
}

static auto strong_outline() -> COLORREF
{
    return is_dark() ? RGB(0x9A, 0x9A, 0x9A) : RGB(0x86, 0x86, 0x86);
}

static auto accent() -> COLORREF
{
    return to_colorref(accent_color(is_dark()));
}

static auto solid(COLORREF color) -> Gdiplus::Color
{
    return {GetRValue(color), GetGValue(color), GetBValue(color)};
}

static void start_gdiplus()
{
    static const auto token = [] {
        ULONG_PTR started = 0;
        const Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&started, &input, nullptr);
        return started;
    }();
    static_cast<void>(token);
}

static auto to_float(const RECT& area) -> Gdiplus::RectF
{
    return {static_cast<float>(area.left), static_cast<float>(area.top), static_cast<float>(area.right - area.left),
            static_cast<float>(area.bottom - area.top)};
}

static auto shrunk(Gdiplus::RectF area, float side) -> Gdiplus::RectF
{
    area.Inflate(-side, -side);
    return area;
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

static void fill_round(HDC target, Gdiplus::RectF area, float radius, COLORREF color)
{
    start_gdiplus();
    Gdiplus::Graphics canvas{target};
    canvas.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    canvas.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    Gdiplus::GraphicsPath path;
    round_rect(path, area, radius);
    const Gdiplus::SolidBrush brush{solid(color)};
    canvas.FillPath(&brush, &path);
}

static void draw_ring(HDC target, Gdiplus::RectF area, float width, COLORREF color)
{
    start_gdiplus();
    Gdiplus::Graphics canvas{target};
    canvas.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    canvas.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    Gdiplus::GraphicsPath path;
    round_rect(path, shrunk(area, width / 2), 4 * scale);
    const Gdiplus::Pen pen{solid(color), width};
    canvas.DrawPath(&pen, &path);
}

static void draw_glyph(HDC canvas, const wchar_t* glyph, RECT area, int size, COLORREF color)
{
    const wil::unique_hfont font{CreateFontW(-size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH,
                                             L"Segoe Fluent Icons")};
    const auto previous = wil::SelectObject(canvas, font.get());
    SetBkMode(canvas, TRANSPARENT);
    SetTextColor(canvas, color);
    DrawTextW(canvas, glyph, 1, &area, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
}

static auto hides(HWND control, UINT cue) -> bool
{
    return (static_cast<UINT>(SendMessageW(control, WM_QUERYUISTATE, 0, 0)) & cue) != 0;
}

// ---- Rows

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

static auto plate_of(const NMCUSTOMDRAW& drawing) -> Gdiplus::RectF
{
    RECT area{};
    area.left = LVIR_BOUNDS;
    SendMessageW(drawing.hdr.hwndFrom, LVM_GETITEMRECT, drawing.dwItemSpec, std::bit_cast<LPARAM>(&area));
    auto plate = to_float(area);
    plate.Inflate(-std::round(4 * scale), -1);
    return plate;
}

static void draw_plate(const NMCUSTOMDRAW& drawing, process_mark mark, row_state state)
{
    auto row = plate_of(drawing);
    if (state.is_hot)
    {
        // Covers the hover color of the theme. Elsewhere, the column lines of the theme stay visible.
        RECT area{};
        area.left = LVIR_BOUNDS;
        SendMessageW(drawing.hdr.hwndFrom, LVM_GETITEMRECT, drawing.dwItemSpec, std::bit_cast<LPARAM>(&area));
        FillRect(drawing.hdc, &area, brush_for(drawing.hdc, background_of(style)));
    }
    auto color = background_of(style);
    if (mark != process_mark::none)
    {
        color = background_or_system(mark == process_mark::ended ? style.colors.ended_background
                                                                 : style.colors.arrived_background);
    }
    const int strength = (state.is_selected ? (is_dark() ? 10 : 7) : 0) + (state.is_hot ? (is_dark() ? 6 : 4) : 0);
    if (strength == 0 && color == background_of(style))
    {
        return;
    }
    fill_round(drawing.hdc, row, 4 * scale, blend(color, ink(), strength));
    if (state.is_selected)
    {
        const auto height = std::round(row.Height * 0.55F);
        fill_round(drawing.hdc, {row.X, row.Y + std::round((row.Height - height) / 2), std::round(3 * scale), height},
                   1.5F * scale,
                   state.has_focus ? accent() : foreground_or_system(style.colors.selection_outline));
    }
}

static void draw_row_focus(const NMCUSTOMDRAW& drawing)
{
    auto* const table = drawing.hdr.hwndFrom;
    if (SendMessageW(table, LVM_GETITEMSTATE, drawing.dwItemSpec, LVIS_FOCUSED) != 0 && GetFocus() == table &&
        !hides(table, UISF_HIDEFOCUS))
    {
        draw_ring(drawing.hdc, plate_of(drawing), 2 * scale, text_color_of(style));
    }
}

// Needed only by the documented look: what Windows otherwise does.
static void draw_texts(const monitoring_view& view, const NMCUSTOMDRAW& drawing, COLORREF color, HFONT text,
                       HFONT numbers)
{
    SetBkMode(drawing.hdc, TRANSPARENT);
    SetTextColor(drawing.hdc, color);
    const auto& cells = view.row_at(drawing.dwItemSpec).cells;
    for (std::size_t column = 0; column < cells.size(); ++column)
    {
        RECT area{.left = LVIR_LABEL, .top = static_cast<LONG>(column), .right = 0, .bottom = 0};
        SendMessageW(drawing.hdr.hwndFrom, LVM_GETSUBITEMRECT, drawing.dwItemSpec, std::bit_cast<LPARAM>(&area));
        // Found by comparing pictures. The list view does not tell its own space around the text.
        area.left += column == 0 ? 2 : 6;
        area.right -= column == 0 ? 2 : 8;
        SelectObject(drawing.hdc, static_cast<table_column>(column) == table_column::name ? text : numbers);
        const auto shown = to_utf16(cells.at(column));
        DrawTextW(drawing.hdc, shown.c_str(), static_cast<int>(shown.size()), &area,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS |
                      (table_headings.at(column).is_right_aligned ? DT_RIGHT : DT_LEFT));
    }
}

static HWND filter = nullptr;
static constexpr auto no_match = L"No processes match the filter";

// Our own, because Windows gives its text a fixed gray and size. Also in contrast themes.
static auto draws_empty_text() -> bool
{
    return (proto.shown == look::documented || proto.shown == look::fluent) && GetWindowTextLengthW(filter) != 0;
}

static auto draw_empty_text(const NMCUSTOMDRAW& drawing, HFONT text) -> std::optional<LRESULT>
{
    if (drawing.dwDrawStage == CDDS_PREPAINT)
    {
        return CDRF_NOTIFYPOSTPAINT;
    }
    if (drawing.dwDrawStage != CDDS_POSTPAINT)
    {
        return std::nullopt;
    }
    auto* const table = drawing.hdr.hwndFrom;
    RECT area{};
    GetClientRect(table, &area);
    RECT header{};
    GetClientRect(std::bit_cast<HWND>(SendMessageW(table, LVM_GETHEADER, 0, 0)), &header);
    area.top = header.bottom + to_pixels(24, scale);
    const auto previous = wil::SelectObject(drawing.hdc, text);
    SetBkMode(drawing.hdc, OPAQUE);
    SetBkColor(drawing.hdc, background_of(style));
    SetTextColor(drawing.hdc, text_color_of(style));
    DrawTextW(drawing.hdc, no_match, -1, &area, DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
    return CDRF_DODEFAULT;
}

auto draw_prototype_row(const monitoring_view& view, NMLVCUSTOMDRAW& drawing, HFONT text, HFONT numbers)
    -> std::optional<LRESULT>
{
    auto& item = drawing.nmcd;
    if (view.rows().empty() && draws_empty_text())
    {
        return draw_empty_text(item, text);
    }
    if (!is_drawn_by_us() || item.dwItemSpec >= view.rows().size())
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
        if (proto.shown == look::documented)
        {
            draw_plate(item, mark, state);
            draw_texts(view, item, color, text, numbers);
            draw_row_focus(item);
            return CDRF_SKIPDEFAULT;
        }
        item.uItemState &= ~UINT{CDIS_SELECTED | CDIS_HOT | CDIS_FOCUS};
        drawing.clrText = color;
        drawing.clrTextBk = CLR_NONE;
        return CDRF_NOTIFYSUBITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    case CDDS_ITEMPOSTPAINT:
        draw_row_focus(item);
        return CDRF_DODEFAULT;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM:
        // The theme has drawn its own hover color by now, and this covers it.
        if (drawing.iSubItem == 0)
        {
            draw_plate(item, mark, state);
        }
        drawing.clrText = color;
        drawing.clrTextBk = CLR_NONE;
        SelectObject(item.hdc, static_cast<table_column>(drawing.iSubItem) == table_column::name ? text : numbers);
        return CDRF_NEWFONT;
    default:
        return std::nullopt;
    }
}

auto answer_empty_table(LPARAM lparam) -> std::optional<LRESULT>
{
    if (proto.shown != look::themed || GetWindowTextLengthW(filter) == 0)
    {
        return std::nullopt;
    }
    auto& empty = *std::bit_cast<NMLVEMPTYMARKUP*>(lparam);
    empty.dwFlags = EMF_CENTERED;
    wcscpy_s(empty.szMarkup, no_match);
    return TRUE;
}

// ---- Header

static void draw_heading(const NMCUSTOMDRAW& drawing)
{
    wchar_t text[64]{};
    HDITEMW item{};
    item.mask = HDI_TEXT | HDI_FORMAT;
    item.pszText = text;
    item.cchTextMax = 64;
    SendMessageW(drawing.hdr.hwndFrom, HDM_GETITEMW, drawing.dwItemSpec, std::bit_cast<LPARAM>(&item));
    const auto format = static_cast<unsigned>(item.fmt);
    auto area = drawing.rc;
    FillRect(drawing.hdc, &area, brush_for(drawing.hdc, background_of(style)));
    if ((drawing.uItemState & (CDIS_HOT | CDIS_SELECTED)) != 0)
    {
        auto plate = to_float(area);
        plate.Inflate(-2 * scale, -3 * scale);
        const int strength = (drawing.uItemState & CDIS_SELECTED) != 0 ? 3 : 6;
        fill_round(drawing.hdc, plate, 4 * scale, blend(background_of(style), ink(), strength));
    }
    // The lines between and below the headings.
    const RECT side{.left = area.right - 1, .top = area.top + to_pixels(8, scale), .right = area.right,
                    .bottom = area.bottom - to_pixels(8, scale)};
    FillRect(drawing.hdc, &side, brush_for(drawing.hdc, faint_outline()));
    const RECT below{.left = area.left, .top = area.bottom - 1, .right = area.right, .bottom = area.bottom};
    FillRect(drawing.hdc, &below, brush_for(drawing.hdc, faint_outline()));

    const bool is_right = (format & HDF_JUSTIFYMASK) == HDF_RIGHT;
    area.left += drawing.dwItemSpec == 0 ? to_pixels(text_start, scale) : to_pixels(8, scale);
    area.right -= to_pixels(8, scale);
    SetBkMode(drawing.hdc, TRANSPARENT);
    SetTextColor(drawing.hdc, text_color_of(style));
    SIZE size{};
    GetTextExtentPoint32W(drawing.hdc, text, static_cast<int>(wcslen(text)), &size);
    DrawTextW(drawing.hdc, text, -1, &area,
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS | (is_right ? DT_RIGHT : DT_LEFT));
    if ((format & (HDF_SORTUP | HDF_SORTDOWN)) != 0)
    {
        const int width = to_pixels(20, text_scale);
        RECT arrow = area;
        arrow.left = is_right ? area.right - size.cx - width : area.left + size.cx;
        arrow.right = arrow.left + width;
        draw_glyph(drawing.hdc, (format & HDF_SORTUP) != 0 ? L"\u{e70e}" : L"\u{e70d}", arrow,
                   to_pixels(10, text_scale), text_color_of(style));
    }
}

auto draw_prototype_header(const NMCUSTOMDRAW& drawing) -> std::optional<LRESULT>
{
    if (!is_drawn_by_us())
    {
        return std::nullopt;
    }
    switch (drawing.dwDrawStage)
    {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    case CDDS_ITEMPREPAINT:
        draw_heading(drawing);
        return CDRF_SKIPDEFAULT;
    case CDDS_POSTPAINT: {
        auto* const header = drawing.hdr.hwndFrom;
        RECT last{};
        SendMessageW(header, HDM_GETITEMRECT, static_cast<WPARAM>(SendMessageW(header, HDM_GETITEMCOUNT, 0, 0) - 1),
                     std::bit_cast<LPARAM>(&last));
        RECT rest{};
        GetClientRect(header, &rest);
        rest.left = last.right;
        FillRect(drawing.hdc, &rest, brush_for(drawing.hdc, background_of(style)));
        rest.top = rest.bottom - 1;
        FillRect(drawing.hdc, &rest, brush_for(drawing.hdc, faint_outline()));
        return CDRF_DODEFAULT;
    }
    default:
        return CDRF_DODEFAULT;
    }
}

// ---- Buttons

static auto is_clear_button(HWND button) -> bool
{
    return GetDlgCtrlID(button) == clear_filter_command;
}

static void draw_clear_button(const NMCUSTOMDRAW& drawing)
{
    const bool is_used = (drawing.uItemState & (CDIS_HOT | CDIS_SELECTED)) != 0;
    const auto back = box_background(filter);
    FillRect(drawing.hdc, &drawing.rc, brush_for(drawing.hdc, back));
    auto color = is_dark() ? RGB(0xCF, 0xCF, 0xCF) : RGB(0x5D, 0x5D, 0x5D);
    if (is_contrast())
    {
        color = GetSysColor(is_used ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT);
    }
    if (is_used)
    {
        fill_round(drawing.hdc, to_float(drawing.rc), 4 * scale,
                   is_contrast() ? GetSysColor(COLOR_HIGHLIGHT)
                                 : blend(back, ink(), (drawing.uItemState & CDIS_SELECTED) != 0 ? 4 : 7));
    }
    draw_glyph(drawing.hdc, L"\u{e894}", drawing.rc, to_pixels(12, text_scale), color);
}

static void draw_push_button(const NMCUSTOMDRAW& drawing)
{
    auto* const button = drawing.hdr.hwndFrom;
    auto text = text_of(button);
    const auto arrow = text.find(L'\u{25be}');
    const bool has_menu = arrow != std::wstring::npos;
    if (has_menu)
    {
        text.resize(arrow);
        text.erase(text.find_last_not_of(L' ') + 1);
    }
    auto area = drawing.rc;
    FillRect(drawing.hdc, &area, brush_for(drawing.hdc, bar_background()));
    const bool is_pressed = (drawing.uItemState & CDIS_SELECTED) != 0;
    const bool is_hot = (drawing.uItemState & CDIS_HOT) != 0;
    auto fill = is_dark() ? RGB(0x2D, 0x2D, 0x2D) : RGB(0xFD, 0xFD, 0xFD);
    if (is_pressed || is_hot)
    {
        fill = is_dark() ? (is_pressed ? RGB(0x27, 0x27, 0x27) : RGB(0x3A, 0x3A, 0x3A))
                         : (is_pressed ? RGB(0xE6, 0xE6, 0xE6) : RGB(0xF0, 0xF0, 0xF0));
    }
    const auto shape = to_float(area);
    fill_round(drawing.hdc, shape, 4 * scale, proto.has_strong_outlines ? strong_outline() : faint_outline());
    fill_round(drawing.hdc, shrunk(shape, std::max(1.0F, std::floor(scale))), 3 * scale, fill);

    auto color = text_color_of(style);
    if (is_pressed)
    {
        color = is_dark() ? RGB(0xCF, 0xCF, 0xCF) : RGB(0x5D, 0x5D, 0x5D);
    }
    SetBkMode(drawing.hdc, TRANSPARENT);
    SetTextColor(drawing.hdc, color);
    InflateRect(&area, -to_pixels(11, scale), 0);
    DrawTextW(drawing.hdc, text.c_str(), -1, &area,
              DT_SINGLELINE | DT_VCENTER | (has_menu ? DT_LEFT : DT_CENTER) |
                  (hides(button, UISF_HIDEACCEL) ? DT_HIDEPREFIX : 0));
    if (has_menu)
    {
        area.left = area.right - to_pixels(12, text_scale);
        draw_glyph(drawing.hdc, L"\u{e70d}", area, to_pixels(12, text_scale), color);
    }
    if ((drawing.uItemState & CDIS_FOCUS) != 0 && !hides(button, UISF_HIDEFOCUS))
    {
        draw_ring(drawing.hdc, shrunk(shape, 2 * scale), scale, fill);
        draw_ring(drawing.hdc, shape, 2 * scale, text_color_of(style));
    }
}

auto draw_prototype_button(LPARAM lparam) -> std::optional<LRESULT>
{
    const auto& drawing = *std::bit_cast<const NMCUSTOMDRAW*>(lparam);
    if (drawing.hdr.code != NM_CUSTOMDRAW)
    {
        return std::nullopt;
    }
    const bool is_clear = is_clear_button(drawing.hdr.hwndFrom);
    wchar_t type[16]{};
    GetClassNameW(drawing.hdr.hwndFrom, type, 16);
    if (_wcsicmp(type, WC_BUTTONW) != 0 || (!is_clear && !is_drawn_by_us()))
    {
        return std::nullopt;
    }
    if (drawing.dwDrawStage != CDDS_PREPAINT)
    {
        return CDRF_DODEFAULT;
    }
    is_clear ? draw_clear_button(drawing) : draw_push_button(drawing);
    return CDRF_SKIPDEFAULT;
}

// Never takes the focus from the filter box.
static auto CALLBACK press_clear_button(HWND button, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR /*id*/,
                                        DWORD_PTR /*data*/) noexcept -> LRESULT
{
    const auto is_inside = [&] {
        RECT area{};
        GetClientRect(button, &area);
        return PtInRect(&area, {.x = GET_X_LPARAM(lparam), .y = GET_Y_LPARAM(lparam)}) != FALSE;
    };
    switch (message)
    {
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        SetCapture(button);
        SendMessageW(button, BM_SETSTATE, TRUE, 0);
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == button)
        {
            SendMessageW(button, BM_SETSTATE, is_inside() ? TRUE : FALSE, 0);
        }
        break;
    case WM_LBUTTONUP:
        if (GetCapture() == button)
        {
            ReleaseCapture();
            SendMessageW(button, BM_SETSTATE, FALSE, 0);
            if (is_inside())
            {
                SendMessageW(GetParent(button), WM_COMMAND, clear_filter_command, std::bit_cast<LPARAM>(button));
            }
        }
        return 0;
    default:
        break;
    }
    return DefSubclassProc(button, message, wparam, lparam);
}

auto create_clear_button(HWND window) -> HWND
{
    auto* const button = create_control(window, WC_BUTTONW, 0);
    SetWindowLongPtrW(button, GWLP_ID, clear_filter_command);
    SetWindowTextW(button, L"Clear filter");
    ShowWindow(button, SW_HIDE);
    return button;
}

void show_clear_button(HWND box, HWND clear)
{
    const bool is_shown = proto.shown != look::current && GetWindowTextLengthW(box) != 0;
    if (is_shown != ((static_cast<DWORD>(GetWindowLongPtrW(clear, GWL_STYLE)) & WS_VISIBLE) != 0))
    {
        ShowWindow(clear, is_shown ? SW_SHOWNA : SW_HIDE);
    }
}

// ---- Filter box

static void draw_box(HWND box)
{
    const wil::unique_hdc_window screen{GetWindowDC(box)};
    auto area = area_of(box);
    RECT inside{};
    GetClientRect(box, &inside);
    MapWindowPoints(box, nullptr, std::bit_cast<POINT*>(&inside), 2);
    OffsetRect(&inside, -area.left, -area.top);
    OffsetRect(&area, -area.left, -area.top);
    ExcludeClipRect(screen.get(), inside.left, inside.top, inside.right, inside.bottom);
    // Copied to the screen in one step. Windows asks for the border whenever the pointer enters or leaves the box, and the
    // layers below would flicker.
    const wil::unique_hdc canvas{CreateCompatibleDC(screen.get())};
    const wil::unique_hbitmap buffer{CreateCompatibleBitmap(screen.get(), area.right, area.bottom)};
    const auto selected = wil::SelectObject(canvas.get(), buffer.get());
    FillRect(canvas.get(), &area, brush_for(canvas.get(), bar_background()));
    const bool has_focus = GetFocus() == box;
    if (is_drawn_by_us())
    {
        const auto line = std::max(1.0F, std::floor(scale));
        const auto shape = to_float(area);
        fill_round(canvas.get(), shape, 4 * scale, proto.has_strong_outlines ? strong_outline() : faint_outline());
        {
            // The stronger line at the bottom.
            const auto height = has_focus ? to_pixels(2, scale) : static_cast<int>(line);
            const wil::unique_hrgn bottom{
                CreateRectRgn(0, area.bottom - height, area.right, area.bottom)};
            const int saved = SaveDC(canvas.get());
            ExtSelectClipRgn(canvas.get(), bottom.get(), RGN_AND);
            fill_round(canvas.get(), shape, 4 * scale, has_focus ? accent() : strong_outline());
            RestoreDC(canvas.get(), saved);
            auto fill = shrunk(shape, line);
            fill.Height -= static_cast<float>(height) - line;
            fill_round(canvas.get(), fill, 3 * scale, box_background(has_focus));
        }
    }
    else if (const wil::unique_htheme theme{OpenThemeData(box, L"Edit")}; theme)
    {
        DrawThemeBackground(theme.get(), canvas.get(), EP_EDITBORDER_NOSCROLL, has_focus ? EPSN_FOCUSED : EPSN_NORMAL,
                            &area, nullptr);
    }
    const RECT icon{.left = 0, .top = 0, .right = inside.left + to_pixels(2, text_scale), .bottom = area.bottom};
    const auto color = is_dark() ? RGB(0xCF, 0xCF, 0xCF) : RGB(0x5D, 0x5D, 0x5D);
    draw_glyph(canvas.get(), L"\u{e721}", icon, to_pixels(14, text_scale),
               is_contrast() ? GetSysColor(COLOR_WINDOWTEXT) : color);
    BitBlt(screen.get(), 0, 0, area.right, area.bottom, canvas.get(), 0, 0, SRCCOPY);
}

// Keeps the edit control and only adds space around its text, for the border, the magnifier and the clear button.
static auto CALLBACK widen_box(HWND box, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR /*id*/,
                               DWORD_PTR /*data*/) noexcept -> LRESULT
{
    if (proto.shown == look::current)
    {
        return DefSubclassProc(box, message, wparam, lparam);
    }
    switch (message)
    {
    case WM_NCCALCSIZE: {
        auto& area = *std::bit_cast<RECT*>(lparam);
        const auto height = area.bottom - area.top;
        const auto line = line_height(box);
        area.top += std::max(0L, (height - line) / 2);
        area.bottom = std::min(area.bottom, area.top + line);
        area.left += to_pixels(34, text_scale);
        area.right -= height;
        return 0;
    }
    case WM_NCHITTEST:
        return HTCLIENT;
    case WM_NCPAINT:
        draw_box(box);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS: {
        const auto result = DefSubclassProc(box, message, wparam, lparam);
        RedrawWindow(box, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE | RDW_ERASE);
        InvalidateRect(FindWindowExW(GetParent(box), nullptr, WC_BUTTONW, L"Clear filter"), nullptr, FALSE);
        return result;
    }
    default:
        return DefSubclassProc(box, message, wparam, lparam);
    }
}

void place_prototype(HWND box, HWND clear)
{
    SetWindowPos(box, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    auto area = area_of(box);
    MapWindowPoints(nullptr, GetParent(box), std::bit_cast<POINT*>(&area), 2);
    const auto side = to_pixels(4, text_scale);
    const auto size = area.bottom - area.top - (2 * side);
    SetWindowPos(clear, nullptr, area.right - side - size, area.top + side, size, size, SWP_NOZORDER | SWP_NOACTIVATE);
    RedrawWindow(box, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE);
}

// ---- Status line and everything together

// Microsoft documents no text color for a status line, so the documented look paints it.
static auto CALLBACK paint_status_line(HWND line, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR /*id*/,
                                       DWORD_PTR /*data*/) noexcept -> LRESULT
{
    if (message != WM_PAINT || proto.shown != look::documented || !is_dark())
    {
        return DefSubclassProc(line, message, wparam, lparam);
    }
    PAINTSTRUCT paint{};
    auto* const canvas = BeginPaint(line, &paint);
    RECT area{};
    GetClientRect(line, &area);
    FillRect(canvas, &area, brush_for(canvas, RGB(0x2C, 0x2C, 0x2C)));
    const auto font = wil::SelectObject(canvas, std::bit_cast<HFONT>(SendMessageW(line, WM_GETFONT, 0, 0)));
    SetBkMode(canvas, TRANSPARENT);
    SetTextColor(canvas, text_color_of(style));
    area.left += to_pixels(4, scale);
    DrawTextW(canvas, text_of(line).c_str(), -1, &area, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    EndPaint(line, &paint);
    return 0;
}

static HWND tip = nullptr;

void connect_prototype(HWND box, HWND clear, HWND table, HWND status_line)
{
    filter = box;
    SetWindowLongPtrW(box, GWL_STYLE, GetWindowLongPtrW(box, GWL_STYLE) | WS_CLIPSIBLINGS);
    SetWindowSubclass(box, &widen_box, 50, 0);
    SetWindowSubclass(clear, &press_clear_button, 51, 0);
    SetWindowSubclass(std::bit_cast<HWND>(SendMessageW(table, LVM_GETHEADER, 0, 0)), &raise_header, 52, 0);
    SetWindowSubclass(status_line, &paint_status_line, 53, 0);
    tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP, CW_USEDEFAULT, 0, 0, 0,
                          GetParent(box), nullptr, nullptr, nullptr);
    wchar_t text[]{L"Clear filter"};
    TTTOOLINFOW tool{};
    tool.cbSize = sizeof(tool);
    tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    tool.hwnd = GetParent(box);
    tool.uId = std::bit_cast<UINT_PTR>(clear);
    tool.lpszText = text;
    SendMessageW(tip, TTM_ADDTOOLW, 0, std::bit_cast<LPARAM>(&tool));
}

void theme_prototype(HWND pause, HWND interval, HWND box, HWND table, HWND status_line)
{
    if (proto.shown == look::current)
    {
        return;
    }
    const bool is_themed_dark = is_dark() && proto.shown != look::documented;
    set_bar_theme(tip, is_themed_dark);
    if (is_themed_dark)
    {
        set_bar_theme(pause, true);
        set_bar_theme(interval, true);
    }
    if (is_dark() && proto.shown == look::documented)
    {
        for (auto* const control : {pause, interval, table})
        {
            set_control_theme(control, color_mode::light);
        }
        for (auto* const bar : {std::bit_cast<HWND>(SendMessageW(table, LVM_GETHEADER, 0, 0)), box, status_line})
        {
            set_bar_theme(bar, false);
        }
        set_menu_theme(false);
    }
}
