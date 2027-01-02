#include "process_table.h"
#include "monitoring_view.h"
#include "prototype_look.h"
#include "system_theme.h"
#include "window_helpers.h"
#include "window_messages.h"
#include "window_style.h"

// CommCtrl.h does not include what it needs.
#include <Windows.h>

#include <CommCtrl.h>
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>
#include <wil/resource.h>
#include <wil/result_macros.h>

static constexpr UINT_PTR input_reporter = 1;
static constexpr UINT_PTR header_connector = 2;

static auto system_index(system_color color) -> int
{
    using enum system_color;
    switch (color)
    {
    case window:
        return COLOR_WINDOW;
    case window_text:
        return COLOR_WINDOWTEXT;
    case highlight:
        return COLOR_HIGHLIGHT;
    case highlight_text:
        return COLOR_HIGHLIGHTTEXT;
    }
    std::unreachable();
}

static auto look_up(const row_color& color) -> COLORREF
{
    const auto* const rgb = std::get_if<std::uint32_t>(&color);
    return rgb != nullptr ? to_colorref(*rgb) : GetSysColor(system_index(std::get<system_color>(color)));
}

static auto table_header(HWND table) -> HWND
{
    return std::bit_cast<HWND>(SendMessageW(table, LVM_GETHEADER, 0, 0));
}

static void fill_cell(const monitoring_view& view, LVITEMW& item)
{
    const auto row = static_cast<std::size_t>(item.iItem);
    // While rows are being removed, the list can still ask for one of them.
    if ((item.mask & LVIF_TEXT) == 0 || row >= view.rows().size())
    {
        return;
    }
    auto text = to_utf16(view.row_at(row).cells.at(static_cast<std::size_t>(item.iSubItem)));
    text.resize(std::min(text.size(), static_cast<std::size_t>(item.cchTextMax) - 1), L'\0');
    std::ranges::copy_n(text.c_str(), std::ssize(text) + 1, item.pszText);
}

static auto is_selected(const NMCUSTOMDRAW& drawing) -> bool
{
    return SendMessageW(drawing.hdr.hwndFrom, LVM_GETITEMSTATE, drawing.dwItemSpec, LVIS_SELECTED) != 0;
}

static void color_row(const monitoring_view& view, const window_style& style, NMLVCUSTOMDRAW& drawing)
{
    const auto row = drawing.nmcd.dwItemSpec;
    if (drawing.nmcd.dwDrawStage != CDDS_ITEMPREPAINT || row >= view.rows().size())
    {
        return;
    }
    const bool is_highlighted = is_selected(drawing.nmcd) && GetFocus() == drawing.nmcd.hdr.hwndFrom;
    const auto [text, background] = choose_row_style(style.colors, view.row_at(row).mark, is_highlighted);
    drawing.clrText = look_up(text);
    drawing.clrTextBk = look_up(background);
    if (style.colors.mode == color_mode::contrast)
    {
        // Otherwise the theme draws its own background, which need not fit the color of the text.
        drawing.nmcd.uItemState &= ~UINT{CDIS_SELECTED};
    }
}

// The themes of Windows show the selection of a table without the focus only faintly.
static void outline_selection(const NMCUSTOMDRAW& drawing, const window_style& style)
{
    auto* const table = drawing.hdr.hwndFrom;
    if (drawing.dwDrawStage != CDDS_ITEMPOSTPAINT || GetFocus() == table || !is_selected(drawing))
    {
        return;
    }
    RECT row{};
    row.left = LVIR_BOUNDS;
    SendMessageW(table, LVM_GETITEMRECT, drawing.dwItemSpec, std::bit_cast<LPARAM>(&row));
    FrameRect(drawing.hdc, &row, brush_for(drawing.hdc, foreground_or_system(style.colors.selection_outline)));
}

static auto draw_cell(const NMLVCUSTOMDRAW& drawing, HFONT text, HFONT numbers) -> LRESULT
{
    switch (drawing.nmcd.dwDrawStage)
    {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        return CDRF_NOTIFYSUBITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM:
        SelectObject(drawing.nmcd.hdc,
                     static_cast<table_column>(drawing.iSubItem) == table_column::name ? text : numbers);
        return CDRF_NEWFONT;
    default:
        return CDRF_DODEFAULT;
    }
}

static auto draw_heading(const NMCUSTOMDRAW& drawing, const window_style& style) -> LRESULT
{
    if (drawing.dwDrawStage == CDDS_ITEMPREPAINT)
    {
        SetTextColor(drawing.hdc, text_color_of(style));
    }
    return drawing.dwDrawStage == CDDS_PREPAINT ? CDRF_NOTIFYITEMDRAW : CDRF_DODEFAULT;
}

// Stands for no row in a result, and for all rows when setting a state.
static constexpr LRESULT no_row = -1;

static auto find_typed_name(const monitoring_view& view, const NMLVFINDITEMW& search) -> LRESULT
{
    if (constexpr UINT by_text = LVFI_STRING | LVFI_PARTIAL; (search.lvfi.flags & by_text) == 0)
    {
        return no_row;
    }
    const auto row = view.find_name(to_utf8(search.lvfi.psz), static_cast<std::size_t>(std::max(search.iStart, 0)));
    return row.has_value() ? static_cast<LRESULT>(*row) : no_row;
}

static auto row_with(HWND table, UINT state) -> std::optional<std::size_t>
{
    const auto row = SendMessageW(table, LVM_GETNEXTITEM, static_cast<WPARAM>(no_row), state);
    return row == no_row ? std::nullopt : std::optional{static_cast<std::size_t>(row)};
}

static auto position_in(HWND table) -> table_position
{
    return {.selected = row_with(table, LVNI_SELECTED), .focused = row_with(table, LVNI_FOCUSED)};
}

static auto is_input(UINT message) -> bool
{
    return (message >= WM_KEYFIRST && message <= WM_KEYLAST) || (message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) ||
           message == WM_VSCROLL || message == WM_HSCROLL;
}

// For the table and its header. Unlike the message loop, it also sees input while a scroll bar is dragged.
// The data points to the last pointer position in either of them.
static auto CALLBACK report_input(HWND control, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR /*id*/,
                                  DWORD_PTR data) noexcept -> LRESULT
{
    // Windows also sends WM_MOUSEMOVE when something changes below a pointer at rest, as when the window opens.
    if (is_input(message) &&
        (message != WM_MOUSEMOVE ||
         std::exchange(*std::bit_cast<std::optional<LPARAM>*>(data), lparam).value_or(lparam) != lparam))
    {
        SendMessageW(GetAncestor(control, GA_ROOT), table_input, 0, 0);
    }
    if (message == WM_NCDESTROY)
    {
        RemoveWindowSubclass(control, &report_input, input_reporter);
    }
    return DefSubclassProc(control, message, wparam, lparam);
}

// Connects the header with the window: the header asks only the table how to draw itself, and the window tells only the
// table about new system colors.
static auto CALLBACK connect_header(HWND table, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR /*id*/,
                                    DWORD_PTR /*data*/) noexcept -> LRESULT
{
    if (message == WM_NOTIFY)
    {
        if (const auto& header = *std::bit_cast<const NMHDR*>(lparam);
            header.code == NM_CUSTOMDRAW && header.hwndFrom == table_header(table))
        {
            return SendMessageW(GetParent(table), message, wparam, lparam);
        }
    }
    if (message == WM_SYSCOLORCHANGE)
    {
        SendMessageW(table_header(table), message, wparam, lparam);
    }
    if (message == WM_NCDESTROY)
    {
        RemoveWindowSubclass(table, &connect_header, header_connector);
    }
    return DefSubclassProc(table, message, wparam, lparam);
}

process_table::process_table(HWND window, monitoring_view& shown_view, const window_style& initial_style)
    : view{shown_view}, style{initial_style},
      // Screen readers take the name of the table from the text control created just before it.
      label{create_control(window, WC_STATICW, SS_NOPREFIX)},
      table{create_control(window, WC_LISTVIEWW,
                           WS_GROUP | WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_SINGLESEL)}
{
    ShowWindow(label, SW_HIDE);
    SendMessageW(table, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT);
    for (std::size_t index = 0; index < table_headings.size(); ++index)
    {
        const auto& heading = table_headings.at(index);
        auto text = to_utf16(heading.text);
        LVCOLUMNW column{};
        column.mask = LVCF_FMT | LVCF_WIDTH | LVCF_TEXT;
        column.fmt = heading.is_right_aligned ? LVCFMT_RIGHT : LVCFMT_LEFT;
        column.cx = style.column_widths.at(index);
        column.pszText = text.data();
        THROW_LAST_ERROR_IF(SendMessageW(table, LVM_INSERTCOLUMNW, index, std::bit_cast<LPARAM>(&column)) == -1);
    }
    for (auto* const control : {table, table_header(table)})
    {
        THROW_IF_WIN32_BOOL_FALSE(
            SetWindowSubclass(control, &report_input, input_reporter, std::bit_cast<DWORD_PTR>(&last_pointer)));
    }
    THROW_IF_WIN32_BOOL_FALSE(SetWindowSubclass(table, &connect_header, header_connector, 0));
}

auto process_table::handle() const -> HWND
{
    return table;
}

auto process_table::height_of(int rows) const -> int
{
    // The list adds one row, which leaves room for a horizontal scroll bar.
    return HIWORD(SendMessageW(table, LVM_APPROXIMATEVIEWRECT, static_cast<WPARAM>(rows), MAKELPARAM(-1, -1)));
}

void process_table::show()
{
    show_rows();
    show_sorting();
}

void process_table::apply_style(const window_style& next_style, table_fonts next_fonts)
{
    const auto previous = std::exchange(style, next_style);
    fonts = next_fonts;
    SendMessageW(table, WM_SETFONT, std::bit_cast<WPARAM>(fonts.text), TRUE);
    for (std::size_t index = 0; index < table_headings.size(); ++index)
    {
        // Keeps the proportions that the user has chosen.
        const auto width = MulDiv(static_cast<int>(SendMessageW(table, LVM_GETCOLUMNWIDTH, index, 0)),
                                  style.column_widths.at(index), previous.column_widths.at(index));
        SendMessageW(table, LVM_SETCOLUMNWIDTH, index, width);
    }
    shape_rows(table);
}

void process_table::apply_colors(const color_style& colors)
{
    style.colors = colors;
    set_control_theme(table, colors.mode);
    set_bar_theme(table_header(table), colors.mode == color_mode::dark);
    for (const UINT message : {LVM_SETBKCOLOR, LVM_SETTEXTBKCOLOR})
    {
        SendMessageW(table, message, 0, static_cast<LPARAM>(background_of(style)));
    }
    SendMessageW(table, LVM_SETTEXTCOLOR, 0, static_cast<LPARAM>(text_color_of(style)));
}

static void move_state(HWND table, UINT state, std::optional<std::size_t> row)
{
    LVITEMW item{};
    item.state = row.has_value() ? state : 0;
    item.stateMask = state;
    SendMessageW(table, LVM_SETITEMSTATE, row.value_or(static_cast<std::size_t>(no_row)), std::bit_cast<LPARAM>(&item));
}

// Changes only what differs, because each change raises an event for screen readers.
static void move_position(HWND table, table_position target)
{
    const auto current = position_in(table);
    if (current.selected != target.selected)
    {
        move_state(table, LVIS_SELECTED, target.selected);
    }
    if (current.focused != target.focused)
    {
        move_state(table, LVIS_FOCUSED, target.focused);
    }
}

void process_table::show_rows()
{
    const auto count = view.rows().size();
    const auto shown = static_cast<std::size_t>(SendMessageW(table, LVM_GETITEMCOUNT, 0, 0));
    // LVM_SETITEMCOUNT would raise a focus event. Only one of the loops has work to do.
    for (const auto row : std::views::iota(std::min(count, shown), count))
    {
        LVITEMW item{};
        item.iItem = static_cast<int>(row);
        THROW_LAST_ERROR_IF(SendMessageW(table, LVM_INSERTITEMW, 0, std::bit_cast<LPARAM>(&item)) == -1);
    }
    // Before deleting, which would move the focus from a deleted row to another one.
    move_position(table, view.position());
    for (const auto row : std::views::iota(count, std::max(count, shown)) | std::views::reverse)
    {
        SendMessageW(table, LVM_DELETEITEM, row, 0);
    }
    shown_rows.resize(count);
    for (const auto index : std::views::iota(std::size_t{0}, count))
    {
        const auto& row = view.row_at(index);
        if (auto& last = shown_rows.at(index); last.mark != row.mark || last.cells != row.cells)
        {
            last = {.cells = row.cells, .mark = row.mark};
            SendMessageW(table, LVM_REDRAWITEMS, index, static_cast<LPARAM>(index));
        }
    }
}

void process_table::show_sorting() const
{
    auto name = to_utf16(view.table_name());
    // Windows leaves the first & out of the accessible name, as if it marked an access key.
    if (const auto first = name.find(L'&', 0); first != std::wstring::npos)
    {
        name.insert(first, 1, L'&');
    }
    show_text(label, name);
    const auto& [sorted, is_descending] = view.sorting();
    auto* const header = table_header(table);
    for (std::size_t index = 0; index < table_headings.size(); ++index)
    {
        HDITEMW item{};
        item.mask = HDI_FORMAT;
        SendMessageW(header, HDM_GETITEMW, index, std::bit_cast<LPARAM>(&item));
        const unsigned arrow = is_descending ? HDF_SORTDOWN : HDF_SORTUP;
        const auto without_arrow = static_cast<unsigned>(item.fmt) & ~unsigned{HDF_SORTDOWN | HDF_SORTUP};
        const auto format =
            static_cast<int>(index == std::to_underlying(sorted) ? without_arrow | arrow : without_arrow);
        if (std::exchange(item.fmt, format) != format)
        {
            SendMessageW(header, HDM_SETITEMW, index, std::bit_cast<LPARAM>(&item));
        }
    }
}

auto process_table::answer(LPARAM lparam) -> std::optional<LRESULT>
{
    const auto& header = *std::bit_cast<const NMHDR*>(lparam);
    if (header.hwndFrom == table_header(table) && header.code == NM_CUSTOMDRAW)
    {
        if (const auto drawn = draw_prototype_header(*std::bit_cast<const NMCUSTOMDRAW*>(lparam)))
        {
            return drawn;
        }
    }
    if (header.hwndFrom == table_header(table) && header.code == NM_CUSTOMDRAW && style.colors.mode == color_mode::dark)
    {
        return draw_heading(*std::bit_cast<const NMCUSTOMDRAW*>(lparam), style);
    }
    if (header.hwndFrom != table)
    {
        return std::nullopt;
    }
    switch (header.code)
    {
    case LVN_GETDISPINFOW:
        fill_cell(view, std::bit_cast<NMLVDISPINFOW*>(lparam)->item);
        return 0;
    case LVN_GETEMPTYMARKUP:
        return answer_empty_table(lparam);
    case NM_CUSTOMDRAW:
        if (const auto drawn = draw_prototype_row(view, *std::bit_cast<NMLVCUSTOMDRAW*>(lparam), fonts.text,
                                                  fonts.numbers))
        {
            return drawn;
        }
        color_row(view, style, *std::bit_cast<NMLVCUSTOMDRAW*>(lparam));
        outline_selection(*std::bit_cast<const NMCUSTOMDRAW*>(lparam), style);
        return draw_cell(*std::bit_cast<const NMLVCUSTOMDRAW*>(lparam), fonts.text, fonts.numbers);
    case LVN_COLUMNCLICK:
        SendMessageW(GetParent(table), WM_COMMAND,
                     static_cast<WORD>(first_sort_command + std::bit_cast<const NMLISTVIEW*>(lparam)->iSubItem), 0);
        return 0;
    case LVN_ITEMCHANGED:
        // Needs no refresh: the table already shows it, and no other control depends on it.
        view.set_position(position_in(table));
        return 0;
    case LVN_ODFINDITEMW:
        return find_typed_name(view, *std::bit_cast<const NMLVFINDITEMW*>(lparam));
    default:
        return std::nullopt;
    }
}

static void add_item(HMENU menu, UINT flags, UINT_PTR command_or_menu, std::string_view text)
{
    THROW_IF_WIN32_BOOL_FALSE(AppendMenuW(menu, flags, command_or_menu, to_utf16(text).c_str()));
}

static auto with_key(std::string_view text, const shortcut& shown) -> std::string
{
    return std::format("{}\t{}", text, shown.key_text);
}

static auto create_table_menu(table_column sorted, bool can_copy) -> wil::unique_hmenu
{
    wil::unique_hmenu columns{CreatePopupMenu()};
    THROW_LAST_ERROR_IF_NULL(columns);
    for (std::size_t index = 0; index < table_headings.size(); ++index)
    {
        add_item(columns.get(), MF_STRING, first_sort_command + index, table_headings.at(index).text);
    }
    constexpr auto last = static_cast<UINT>(first_sort_command + table_headings.size() - 1);
    THROW_IF_WIN32_BOOL_FALSE(CheckMenuRadioItem(columns.get(), first_sort_command, last,
                                                 first_sort_command + UINT{std::to_underlying(sorted)}, MF_BYCOMMAND));
    wil::unique_hmenu menu{CreatePopupMenu()};
    THROW_LAST_ERROR_IF_NULL(menu);
    add_item(menu.get(), can_copy ? MF_ENABLED : MF_GRAYED, copy_selected_row,
             with_key(copy_command_text, copy_shortcut));
    add_item(menu.get(), MF_POPUP, std::bit_cast<UINT_PTR>(columns.get()), sort_command_text);
    // It now belongs to the other menu.
    columns.release();
    add_item(menu.get(), MF_STRING, update_row_order, with_key(update_order_command_text, update_order_shortcut));
    return menu;
}

// On the screen, for a menu opened with the keyboard: below the row, or below the header if there is none in sight.
static auto menu_place(HWND table, std::optional<std::size_t> row) -> POINT
{
    RECT visible{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(table, &visible));
    RECT header{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(table_header(table), &header));
    POINT place{.x = 0, .y = header.bottom};
    if (row.has_value())
    {
        RECT name{};
        name.left = LVIR_LABEL;
        SendMessageW(table, LVM_GETITEMRECT, *row, std::bit_cast<LPARAM>(&name));
        place = {.x = std::max(name.left, visible.left),
                 .y = std::clamp(name.bottom, header.bottom, std::max(header.bottom, visible.bottom))};
    }
    THROW_IF_WIN32_BOOL_FALSE(ClientToScreen(table, &place));
    return place;
}

auto process_table::open_menu(LPARAM lparam) const -> WORD
{
    constexpr LPARAM from_keyboard = -1;
    const auto [x, y] = std::bit_cast<POINTS>(static_cast<DWORD>(lparam));
    const auto place = lparam == from_keyboard ? menu_place(table, view.position().selected) : POINT{.x = x, .y = y};
    const auto header = area_of(table_header(table));
    // Any other click has already selected its row, or cleared the selection.
    const bool is_for_header = lparam != from_keyboard && PtInRect(&header, place) != FALSE;
    const auto menu = create_table_menu(view.sorting().column, !is_for_header && view.copied_text().has_value());
    return static_cast<WORD>(
        TrackPopupMenuEx(menu.get(), TPM_RETURNCMD | TPM_RIGHTBUTTON, place.x, place.y, GetParent(table), nullptr));
}
