// Before the other headers, so that they define PROPID_ACC_NAME. No library contains it.
#include <initguid.h> // IWYU pragma: keep

#include "main_window.h"
#include "monitoring.h"
#include "monitoring_view.h"
#include "monitoring_worker.h"
#include "system_theme.h"
#include "window_style.h"

// CommCtrl.h does not include what it needs.
#include <Windows.h>

#include <CommCtrl.h>
#include <UIAutomationCore.h>
#include <UIAutomationCoreApi.h>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dwmapi.h>
#include <exception>
#include <format>
#include <functional>
#include <memory>
#include <oaidl.h>
#include <oleacc.h>
#include <optional>
#include <propvarutil.h>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wil/win32_helpers.h>

static constexpr auto class_name = L"ProcessScope";
static constexpr UINT update_ready = WM_APP;
// WPARAM: the message of an input in the table. LPARAM: its LPARAM. Dialog messages use the first WM_USER numbers.
static constexpr UINT table_input = WM_USER + 100;
static constexpr UINT open_menu = WM_USER + 102;
// The first command numbers belong to standard buttons, such as IDOK.
static constexpr WORD update_row_order = 100;
static constexpr WORD choose_interval = 102;
static constexpr WORD copy_selected_row = 120;
static constexpr WORD first_sort_command = 130;
static constexpr UINT_PTR input_reporter = 1;
static constexpr UINT_PTR header_forwarder = 2;
static constexpr UINT_PTR place_keeper = 3;

// Invalid text becomes replacement characters.
static auto to_utf16(std::string_view text) -> std::wstring
{
    if (text.empty())
    {
        return {};
    }
    // No character needs more units in UTF-16 than in UTF-8.
    std::wstring result(text.size(), L'\0');
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
                                         static_cast<int>(result.size()));
    THROW_LAST_ERROR_IF(size == 0);
    result.resize(static_cast<std::size_t>(size), L'\0');
    return result;
}

// Invalid text becomes replacement characters.
static auto to_utf8(std::wstring_view text) -> std::string
{
    if (text.empty())
    {
        return {};
    }
    constexpr std::size_t max_bytes_per_unit = 3;
    std::string result(text.size() * max_bytes_per_unit, '\0');
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
                                         static_cast<int>(result.size()), nullptr, nullptr);
    THROW_LAST_ERROR_IF(size == 0);
    result.resize(static_cast<std::size_t>(size), '\0');
    return result;
}

main_window::main_window(monitoring_api source, message_handler first_handler)
    : main_window{std::move(source), std::move(first_handler), &is_screen_reader_flag_set}
{
}

main_window::main_window(monitoring_api source, message_handler first_handler, std::function<bool()> flag_reader)
    : api{std::move(source)}, handler{std::move(first_handler)}, read_screen_reader_flag{std::move(flag_reader)}
{
    auto* const instance = wil::GetModuleInstanceHandle();
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = &procedure;
    window_class.cbWndExtra = sizeof(LONG_PTR);
    window_class.hInstance = instance;
    // Windows also takes the small icon from this resource.
    window_class.hIcon = LoadIconW(instance, L"app_icon");
    THROW_LAST_ERROR_IF_NULL(window_class.hIcon);
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = class_name;
    THROW_LAST_ERROR_IF(RegisterClassExW(&window_class) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS);
    if (CreateWindowExW(0, class_name, L"ProcessScope", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT,
                        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, instance, this) == nullptr)
    {
        const auto error = GetLastError();
        // The quit message from WM_DESTROY would close the caller's message box at once.
        MSG quit{};
        PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE);
        if (failure)
        {
            std::rethrow_exception(failure);
        }
        THROW_WIN32(error);
    }
}

main_window::~main_window()
{
    if (window != nullptr)
    {
        DestroyWindow(window);
    }
}

auto main_window::handle() const -> HWND
{
    return window;
}

void main_window::run(int show_command)
{
    std::array keys{ACCEL{.fVirt = FVIRTKEY, .key = VK_F5, .cmd = update_row_order},
                    ACCEL{.fVirt = FVIRTKEY | FCONTROL, .key = 'C', .cmd = copy_selected_row}};
    const wil::unique_haccel shortcuts{CreateAcceleratorTableW(keys.data(), static_cast<int>(keys.size()))};
    THROW_LAST_ERROR_IF_NULL(shortcuts);
    ShowWindow(window, show_command);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        // IsDialogMessageW handles Tab, Enter and the underlined characters of the buttons.
        if (TranslateAcceleratorW(window, shortcuts.get(), &message) == 0 &&
            IsDialogMessageW(window, &message) == FALSE)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    if (failure)
    {
        std::rethrow_exception(failure);
    }
}

auto main_window::procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept -> LRESULT
{
    if (message == WM_NCCREATE)
    {
        auto* const created = static_cast<main_window*>(std::bit_cast<const CREATESTRUCTW*>(lparam)->lpCreateParams);
        created->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, std::bit_cast<LONG_PTR>(created));
    }
    // Some messages arrive before WM_NCCREATE.
    auto* const self = std::bit_cast<main_window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    const auto result = self == nullptr ? std::nullopt : self->try_handle(message, wparam, lparam);
    if (message == WM_NCDESTROY && self != nullptr)
    {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->window = nullptr;
    }
    return result.has_value() ? *result : DefWindowProcW(window, message, wparam, lparam);
}

auto main_window::try_handle(UINT message, WPARAM wparam, LPARAM lparam) noexcept -> std::optional<LRESULT>
try
{
    return failure && message != WM_DESTROY ? std::nullopt : handle_message(message, wparam, lparam);
}
catch (...)
{
    // A message sent while handling this one can have failed first.
    if (!failure)
    {
        failure = std::current_exception();
    }
    if (message == WM_CREATE)
    {
        return -1;
    }
    // A modal loop can swallow a quit message, but not this one.
    FAIL_FAST_IF_WIN32_BOOL_FALSE(PostMessageW(window, WM_CLOSE, 0, 0));
    return std::nullopt;
}

static auto to_colorref(std::uint32_t color) -> COLORREF
{
    constexpr unsigned unused_bits = 8;
    return std::byteswap(color) >> unused_bits;
}

static auto background_or_system(std::optional<std::uint32_t> color) -> COLORREF
{
    return color.has_value() ? to_colorref(*color) : GetSysColor(COLOR_WINDOW);
}

static auto foreground_or_system(std::optional<std::uint32_t> color) -> COLORREF
{
    return color.has_value() ? to_colorref(*color) : GetSysColor(COLOR_WINDOWTEXT);
}

static auto background_of(const window_style& style) -> COLORREF
{
    return background_or_system(style.colors.background);
}

static auto text_color_of(const window_style& style) -> COLORREF
{
    return foreground_or_system(style.colors.foreground);
}

// Belongs to Windows, and keeps the color until the next call for the canvas.
static auto brush_for(HDC canvas, COLORREF color) -> HBRUSH
{
    SetDCBrushColor(canvas, color);
    return static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
}

static void fill_background(HWND window, HDC canvas, COLORREF color)
{
    RECT area{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(window, &area));
    FillRect(canvas, &area, brush_for(canvas, color));
}

static auto area_of(HWND window) -> RECT
{
    RECT area{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(window, &area));
    return area;
}

static auto table_header(HWND table) -> HWND
{
    return std::bit_cast<HWND>(SendMessageW(table, LVM_GETHEADER, 0, 0));
}

// Uses the extra bytes of the window. While the window becomes active, its controls do not have the focus yet.
static void remember_focus(HWND window)
{
    if (auto* const focus = GetFocus(); IsChild(window, focus) != FALSE)
    {
        SetWindowLongPtrW(window, 0, std::bit_cast<LONG_PTR>(focus));
    }
}

static void restore_focus(HWND window, HWND first)
{
    auto* const last = std::bit_cast<HWND>(GetWindowLongPtrW(window, 0));
    SetFocus(last != nullptr ? last : first);
}

auto main_window::handle_message(UINT message, WPARAM wparam, LPARAM lparam) -> std::optional<LRESULT>
{
    if (message == WM_DESTROY)
    {
        theme = nullptr;
        // Waits for a running capture.
        worker = nullptr;
        accessible_names->ClearHwndProps(interval_button, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF,
                                         &PROPID_ACC_NAME, 1);
        accessible_names->ClearHwndProps(message_bar, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF,
                                         &LiveSetting_Property_GUID, 1);
        PostQuitMessage(EXIT_SUCCESS);
        return 0;
    }
    if (const auto result = handler ? handler(message, wparam, lparam) : std::nullopt; result.has_value())
    {
        return result;
    }
    switch (message)
    {
    case WM_CREATE:
        create_controls();
        theme = std::make_unique<system_theme>(window);
        open_at_default_size();
        start_monitoring();
        return 0;
    case WM_SIZE:
        lay_out();
        return 0;
    case WM_WINDOWPOSCHANGED:
        // After a text size change, the title bar gets another height, but Windows can leave out WM_SIZE. It also keeps
        // what the controls have drawn at their previous places.
        if (status_line != nullptr && (std::bit_cast<const WINDOWPOS*>(lparam)->flags & SWP_FRAMECHANGED) != 0)
        {
            lay_out();
            RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        }
        return std::nullopt;
    case WM_GETMINMAXINFO:
        // The first one arrives before the controls exist.
        if (status_line != nullptr)
        {
            limit_size(*std::bit_cast<MINMAXINFO*>(lparam));
        }
        return 0;
    case WM_DPICHANGED:
        settings.display_dpi = HIWORD(wparam);
        apply_style(*std::bit_cast<const RECT*>(lparam));
        return 0;
    case text_size_changed:
        settings.text_percent = static_cast<unsigned>(wparam);
        apply_style(area_of(window));
        return 0;
    case colors_changed:
        settings.mode = static_cast<color_mode>(wparam);
        settings.has_dark_theme = lparam != 0;
        style = choose_style(settings);
        apply_colors();
        return 0;
    case colors_outdated:
        SendMessageW(window, colors_changed, std::to_underlying(theme->mode()), LPARAM{has_dark_theme()});
        return 0;
    case WM_SYSCOLORCHANGE:
        for (auto* const control : {table, table_header(table), status_line})
        {
            SendMessageW(control, message, wparam, lparam);
        }
        PostMessageW(window, colors_outdated, 0, 0);
        return std::nullopt;
    case WM_THEMECHANGED:
        PostMessageW(window, colors_outdated, 0, 0);
        return std::nullopt;
    case WM_SETTINGCHANGE:
        if (wparam == SPI_SETHIGHCONTRAST)
        {
            PostMessageW(window, colors_outdated, 0, 0);
        }
        return std::nullopt;
    case WM_ACTIVATE:
        remember_focus(window);
        return std::nullopt;
    case WM_SETFOCUS:
        restore_focus(window, table);
        return 0;
    case WM_ERASEBKGND:
        fill_background(window, std::bit_cast<HDC>(wparam), background_of(style));
        return TRUE;
    case WM_CTLCOLORBTN:
        // The background around the buttons.
        return std::bit_cast<LRESULT>(brush_for(std::bit_cast<HDC>(wparam), background_of(style)));
    case WM_DRAWITEM:
        draw_message(*std::bit_cast<const DRAWITEMSTRUCT*>(lparam));
        return TRUE;
    case WM_NOTIFY:
        return handle_notification(lparam);
    case WM_COMMAND:
        return handle_command(LOWORD(wparam));
    case WM_CONTEXTMENU:
        // The table also asks for its header.
        if (std::bit_cast<HWND>(wparam) != table)
        {
            return std::nullopt;
        }
        open_table_menu(lparam);
        return 0;
    case copy_failed:
        MessageBeep(MB_OK);
        return 0;
    case DM_GETDEFID:
        // Enter presses the button with this number.
        return MAKELRESULT(GetDlgCtrlID(GetFocus()), DC_HASDEFID);
    case table_input:
        handle_table_input(static_cast<UINT>(wparam), lparam);
        return 0;
    case open_menu:
        open_interval_menu();
        return 0;
    case update_ready:
        show_update();
        return 0;
    default:
        return std::nullopt;
    }
}

auto main_window::handle_command(WORD command) -> std::optional<LRESULT>
{
    if (command >= first_sort_command && command < first_sort_command + table_headings.size())
    {
        view.sort_by(static_cast<table_column>(command - first_sort_command), api.clock.now());
        refresh();
        return 0;
    }
    switch (command)
    {
    case update_row_order:
        view.move_rows(api.clock.now());
        refresh();
        return 0;
    case copy_selected_row:
        copy_row();
        return 0;
    case pause_or_resume_command:
        change_session(view.pause_or_resume(api.clock.now()));
        refresh();
        return 0;
    case choose_interval:
        // The program that presses the button through UI Automation would otherwise wait for the menu to close.
        THROW_IF_WIN32_BOOL_FALSE(PostMessageW(window, open_menu, 0, 0));
        return 0;
    default:
        break;
    }
    if (command < first_interval_command || command >= first_interval_command + interval_choices.size())
    {
        return std::nullopt;
    }
    change_session(view.choose_interval(std::size_t{command} - first_interval_command));
    refresh();
    return 0;
}

static void add_item(HMENU menu, UINT flags, UINT_PTR command_or_menu, std::string_view text)
{
    THROW_IF_WIN32_BOOL_FALSE(AppendMenuW(menu, flags, command_or_menu, to_utf16(text).c_str()));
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
    add_item(menu.get(), can_copy ? MF_ENABLED : MF_GRAYED, copy_selected_row, copy_command_text);
    add_item(menu.get(), MF_POPUP, std::bit_cast<UINT_PTR>(columns.get()), sort_command_text);
    // It now belongs to the other menu.
    columns.release();
    add_item(menu.get(), MF_STRING, update_row_order, update_order_command_text);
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

void main_window::open_table_menu(LPARAM lparam)
{
    constexpr LPARAM from_keyboard = -1;
    const auto [x, y] = std::bit_cast<POINTS>(static_cast<DWORD>(lparam));
    const auto place = lparam == from_keyboard ? menu_place(table, view.position().selected) : POINT{.x = x, .y = y};
    const auto header = area_of(table_header(table));
    // Any other click has already selected its row, or cleared the selection.
    const bool is_for_header = lparam != from_keyboard && PtInRect(&header, place) != FALSE;
    const auto menu = create_table_menu(view.sorting().column, !is_for_header && view.copied_text().has_value());
    view.set_menu_open(true, api.clock.now());
    refresh();
    // Returns after the menu has closed, and possibly also the window.
    const auto command =
        TrackPopupMenuEx(menu.get(), TPM_RETURNCMD | TPM_RIGHTBUTTON, place.x, place.y, window, nullptr);
    view.set_menu_open(false, api.clock.now());
    refresh();
    handle_command(static_cast<WORD>(command));
}

static auto try_copy(HWND owner, const std::wstring& text) -> bool
{
    const auto size = (text.size() + 1) * sizeof(wchar_t);
    wil::unique_hglobal memory{GlobalAlloc(GMEM_MOVEABLE, size)};
    THROW_LAST_ERROR_IF_NULL(memory);
    std::memcpy(wil::unique_hglobal_locked{memory.get()}.get(), text.c_str(), size);
    if (const auto clipboard = wil::open_clipboard(owner);
        !clipboard || EmptyClipboard() == FALSE || SetClipboardData(CF_UNICODETEXT, memory.get()) == nullptr)
    {
        return false;
    }
    // It now belongs to the clipboard.
    memory.release();
    return true;
}

void main_window::copy_row() const
{
    if (const auto text = view.copied_text(); text.has_value() && !try_copy(window, to_utf16(*text)))
    {
        SendMessageW(window, copy_failed, 0, 0);
    }
}

static void fill_cell(const std::vector<table_row>& rows, LVITEMW& item)
{
    const auto row = static_cast<std::size_t>(item.iItem);
    // While rows are being removed, the list can still ask for one of them.
    if ((item.mask & LVIF_TEXT) == 0 || row >= rows.size())
    {
        return;
    }
    auto text = to_utf16(rows.at(row).cells.at(static_cast<std::size_t>(item.iSubItem)));
    text.resize(std::min(text.size(), static_cast<std::size_t>(item.cchTextMax) - 1), L'\0');
    std::ranges::copy_n(text.c_str(), std::ssize(text) + 1, item.pszText);
}

static auto is_selected(const NMCUSTOMDRAW& drawing) -> bool
{
    return SendMessageW(drawing.hdr.hwndFrom, LVM_GETITEMSTATE, drawing.dwItemSpec, LVIS_SELECTED) != 0;
}

// Windows draws the selection over the background.
static void color_row(const std::vector<table_row>& rows, const window_style& style, NMLVCUSTOMDRAW& drawing)
{
    const auto row = drawing.nmcd.dwItemSpec;
    if (drawing.nmcd.dwDrawStage != CDDS_ITEMPREPAINT || row >= rows.size())
    {
        return;
    }
    if (style.colors.mode == color_mode::contrast)
    {
        const bool is_highlighted = is_selected(drawing.nmcd) && GetFocus() == drawing.nmcd.hdr.hwndFrom;
        drawing.clrText = GetSysColor(is_highlighted ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT);
        drawing.clrTextBk = GetSysColor(is_highlighted ? COLOR_HIGHLIGHT : COLOR_WINDOW);
        // Otherwise the theme draws its own background, which need not fit the color of the text.
        drawing.nmcd.uItemState &= ~UINT{CDIS_SELECTED};
        return;
    }
    if (const auto mark = rows.at(row).mark; mark == process_mark::arrived)
    {
        drawing.clrTextBk = background_or_system(style.colors.arrived_background);
    }
    else if (mark == process_mark::ended)
    {
        drawing.clrTextBk = background_or_system(style.colors.ended_background);
        drawing.clrText = foreground_or_system(style.colors.ended_text);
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

auto main_window::handle_notification(LPARAM lparam) -> std::optional<LRESULT>
{
    const auto& header = *std::bit_cast<const NMHDR*>(lparam);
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
        fill_cell(view.rows(), std::bit_cast<NMLVDISPINFOW*>(lparam)->item);
        return 0;
    case NM_CUSTOMDRAW:
        color_row(view.rows(), style, *std::bit_cast<NMLVCUSTOMDRAW*>(lparam));
        outline_selection(*std::bit_cast<const NMCUSTOMDRAW*>(lparam), style);
        return draw_cell(*std::bit_cast<const NMLVCUSTOMDRAW*>(lparam), fonts.text.get(), fonts.numbers.get());
    case LVN_COLUMNCLICK:
        return handle_command(
            static_cast<WORD>(first_sort_command + std::bit_cast<const NMLISTVIEW*>(lparam)->iSubItem));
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

void main_window::handle_table_input(UINT message, LPARAM lparam)
{
    // Windows also sends this when something changes below a pointer at rest, as when the window opens.
    if (message == WM_MOUSEMOVE && std::exchange(last_pointer, lparam).value_or(lparam) == lparam)
    {
        return;
    }
    view.hold_rows(api.clock.now());
    refresh();
}

static auto is_input(UINT message) -> bool
{
    return (message >= WM_KEYFIRST && message <= WM_KEYLAST) || (message >= WM_MOUSEFIRST && message <= WM_MOUSELAST) ||
           message == WM_VSCROLL || message == WM_HSCROLL;
}

// For the table and its header. Unlike the message loop, it also sees input while a scroll bar is dragged.
static auto CALLBACK report_input(HWND control, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR /*id*/,
                                  DWORD_PTR /*data*/) noexcept -> LRESULT
{
    if (is_input(message))
    {
        SendMessageW(GetAncestor(control, GA_ROOT), table_input, message, lparam);
    }
    if (message == WM_NCDESTROY)
    {
        RemoveWindowSubclass(control, &report_input, input_reporter);
    }
    return DefSubclassProc(control, message, wparam, lparam);
}

// Lets the window draw the header, which asks only the table.
static auto CALLBACK forward_header_drawing(HWND table, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR /*id*/,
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
    if (message == WM_NCDESTROY)
    {
        RemoveWindowSubclass(table, &forward_header_drawing, header_forwarder);
    }
    return DefSubclassProc(table, message, wparam, lparam);
}

// After a text size change, Windows moves every control back to its previous size, at any time after the new layout.
// Only these moves are asynchronous.
static auto CALLBACK keep_place(HWND control, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR /*id*/,
                                DWORD_PTR /*data*/) noexcept -> LRESULT
{
    if (message == WM_WINDOWPOSCHANGING)
    {
        if (auto& change = *std::bit_cast<WINDOWPOS*>(lparam); (change.flags & SWP_ASYNCWINDOWPOS) != 0)
        {
            change.flags |= SWP_NOMOVE | SWP_NOSIZE;
        }
    }
    if (message == WM_NCDESTROY)
    {
        RemoveWindowSubclass(control, &keep_place, place_keeper);
    }
    return DefSubclassProc(control, message, wparam, lparam);
}

static auto create_control(HWND parent, const wchar_t* type, DWORD style) -> HWND
{
    auto* const control =
        THROW_LAST_ERROR_IF_NULL(CreateWindowExW(0, type, nullptr, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, parent,
                                                 nullptr, wil::GetModuleInstanceHandle(), nullptr));
    THROW_IF_WIN32_BOOL_FALSE(SetWindowSubclass(control, &keep_place, place_keeper, 0));
    return control;
}

static auto create_button(HWND parent, WORD command) -> HWND
{
    // In its own group, so that the arrow keys do not move the focus.
    auto* const button = create_control(parent, WC_BUTTONW, WS_GROUP | WS_TABSTOP);
    SetWindowLongPtrW(button, GWLP_ID, command);
    return button;
}

void main_window::create_controls()
{
    constexpr INITCOMMONCONTROLSEX classes{.dwSize = sizeof(classes), .dwICC = ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES};
    THROW_IF_WIN32_BOOL_FALSE(InitCommonControlsEx(&classes));
    pause_button = create_button(window, pause_or_resume_command);
    interval_button = create_button(window, choose_interval);
    // Screen readers take the name of the table from the text control created just before it.
    table_label = create_control(window, WC_STATICW, 0);
    ShowWindow(table_label, SW_HIDE);
    table = create_control(window, WC_LISTVIEWW,
                           WS_GROUP | WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_SINGLESEL);
    SendMessageW(table, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT);
    status_line = create_control(window, STATUSCLASSNAMEW, SBARS_SIZEGRIP);
    message_bar = create_control(window, WC_STATICW, SS_OWNERDRAW | SS_NOPREFIX);
    ShowWindow(message_bar, SW_HIDE);
    VARIANT polite{};
    THROW_IF_FAILED(InitVariantFromInt32(Polite, &polite));
    THROW_IF_FAILED(accessible_names->SetHwndProp(message_bar, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF,
                                                  LiveSetting_Property_GUID, polite));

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
    refresh();
    for (auto* const control : {table, table_header(table)})
    {
        THROW_IF_WIN32_BOOL_FALSE(SetWindowSubclass(control, &report_input, input_reporter, 0));
    }
    THROW_IF_WIN32_BOOL_FALSE(SetWindowSubclass(table, &forward_header_drawing, header_forwarder, 0));
}

void main_window::open_at_default_size()
{
    settings = {.display_dpi = GetDpiForWindow(window),
                .text_percent = theme->text_percent(),
                .mode = theme->mode(),
                .has_dark_theme = has_dark_theme()};
    const auto initial = choose_style(settings);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    THROW_IF_WIN32_BOOL_FALSE(GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor));
    const auto& screen = monitor.rcWork;
    // Windows has chosen a position for another size.
    auto area = area_of(window);
    area.left = std::clamp(area.left, screen.left, std::max(screen.left, screen.right - initial.window_width));
    area.top = std::clamp(area.top, screen.top, std::max(screen.top, screen.bottom - initial.window_height));
    area.right = std::min(area.left + initial.window_width, screen.right);
    area.bottom = std::min(area.top + initial.window_height, screen.bottom);
    apply_style(area);
    apply_colors();
}

static auto create_font(const font_style& font) -> wil::unique_hfont
{
    // A negative height is the size of the characters without the space above them.
    wil::unique_hfont created{CreateFontW(-font.size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH,
                                          to_utf16(font.family).c_str())};
    THROW_LAST_ERROR_IF_NULL(created);
    return created;
}

void main_window::apply_style(const RECT& area)
{
    const auto previous = std::exchange(style, choose_style(settings));
    fonts.numbers = create_font(style.numbers);
    fonts.icons = create_font(style.icons);
    auto font = create_font(style.text);
    for (auto* const control : {pause_button, interval_button, table, status_line})
    {
        SendMessageW(control, WM_SETFONT, std::bit_cast<WPARAM>(font.get()), TRUE);
    }
    // The controls have used the previous font until now.
    fonts.text = std::move(font);
    // The status line does not grow with its font.
    SendMessageW(status_line, SB_SETMINHEIGHT, static_cast<WPARAM>(style.status_line_height), 0);
    for (std::size_t index = 0; index < table_headings.size(); ++index)
    {
        // Keeps the proportions that the user has chosen.
        const auto width = MulDiv(static_cast<int>(SendMessageW(table, LVM_GETCOLUMNWIDTH, index, 0)),
                                  style.column_widths.at(index), previous.column_widths.at(index));
        SendMessageW(table, LVM_SETCOLUMNWIDTH, index, width);
    }
    lay_out();
    // Also makes the window larger if it is now below its smallest size.
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window, nullptr, area.left, area.top, area.right - area.left,
                                           area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE));
}

void main_window::apply_colors() const
{
    const bool is_dark = style.colors.mode == color_mode::dark;
    for (auto* const control : {pause_button, interval_button, table})
    {
        set_control_theme(control, style.colors.mode);
    }
    for (auto* const bar : {table_header(table), status_line})
    {
        set_bar_theme(bar, is_dark);
    }
    set_menu_theme(is_dark);
    const BOOL has_dark_title = is_dark ? TRUE : FALSE;
    // Only the title bar keeps the other colors if this fails.
    LOG_IF_FAILED(
        DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &has_dark_title, sizeof(has_dark_title)));
    for (const UINT message : {LVM_SETBKCOLOR, LVM_SETTEXTBKCOLOR})
    {
        SendMessageW(table, message, 0, static_cast<LPARAM>(background_of(style)));
    }
    SendMessageW(table, LVM_SETTEXTCOLOR, 0, static_cast<LPARAM>(text_color_of(style)));
    // At once, so that no part keeps the other colors for longer.
    constexpr UINT everything = RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW;
    THROW_IF_WIN32_BOOL_FALSE(RedrawWindow(window, nullptr, nullptr, everything));
}

static auto command_bar_height(const window_style& style) -> int
{
    return style.button_height + (2 * style.button_margin);
}

// A long word without a place to break continues on the next line too.
static constexpr UINT message_format = DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX;

static auto text_height(HFONT font, std::wstring_view text, int width) -> int
{
    const auto canvas = wil::GetDC(nullptr);
    const auto selected = wil::SelectObject(canvas.get(), font);
    RECT area{.left = 0, .top = 0, .right = width, .bottom = 0};
    return DrawTextW(canvas.get(), text.data(), static_cast<int>(text.size()), &area, message_format | DT_CALCRECT);
}

static auto line_height(HFONT font) -> int
{
    constexpr int enough = 100;
    return text_height(font, L"X", enough);
}

static auto message_text_left(const window_style& style) -> int
{
    return style.message_margin + style.icons.size + style.message_gap;
}

static auto message_bar_height(const window_style& style, int text) -> int
{
    return (2 * style.message_padding) + std::max(style.icons.size, text);
}

void main_window::draw_message(const DRAWITEMSTRUCT& drawing) const
{
    const auto& message = view.message();
    if (!message.has_value())
    {
        return;
    }
    const auto& look = style.colors.messages.at(std::to_underlying(message->kind));
    auto* const canvas = drawing.hDC;
    FillRect(canvas, &drawing.rcItem, brush_for(canvas, background_or_system(look.background)));
    if (style.colors.mode == color_mode::contrast)
    {
        FrameRect(canvas, &drawing.rcItem, brush_for(canvas, text_color_of(style)));
    }
    SetBkMode(canvas, TRANSPARENT);

    const auto line = line_height(fonts.text.get());
    const auto first_row = std::max(style.icons.size, line);
    RECT place{.left = style.message_margin,
               .top = style.message_padding,
               .right = message_text_left(style),
               .bottom = style.message_padding + first_row};
    const auto previous = wil::SelectObject(canvas, fonts.icons.get());
    SetTextColor(canvas, foreground_or_system(look.icon_color));
    DrawTextW(canvas, to_utf16(look.icon).c_str(), -1, &place, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);

    place = {.left = message_text_left(style),
             .top = style.message_padding + ((first_row - line) / 2),
             .right = drawing.rcItem.right - style.message_margin,
             .bottom = drawing.rcItem.bottom};
    SelectObject(canvas, fonts.text.get());
    SetTextColor(canvas, text_color_of(style));
    DrawTextW(canvas, to_utf16(message->text).c_str(), -1, &place, message_format);
}

void main_window::limit_size(MINMAXINFO& limits) const
{
    // The list adds one row, which leaves room for a horizontal scroll bar.
    constexpr WPARAM rows = 3;
    const auto table_size = SendMessageW(table, LVM_APPROXIMATEVIEWRECT, rows, MAKELPARAM(-1, -1));
    const auto status_area = area_of(status_line);
    RECT frame{};
    frame.right = style.pause_button_width + style.interval_button_width + (4 * style.button_margin);
    frame.bottom = command_bar_height(style) + HIWORD(table_size) + status_area.bottom - status_area.top +
                   message_bar_height(style, line_height(fonts.text.get()));
    THROW_IF_WIN32_BOOL_FALSE(AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, settings.display_dpi));
    limits.ptMinTrackSize.x = frame.right - frame.left;
    limits.ptMinTrackSize.y = frame.bottom - frame.top;
}

void main_window::lay_out() const
{
    // The status line places itself.
    SendMessageW(status_line, WM_SIZE, 0, 0);
    if (IsIconic(window) != FALSE)
    {
        return;
    }
    const auto status_area = area_of(status_line);
    RECT area{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(window, &area));
    const auto top = command_bar_height(style);
    const auto height = static_cast<int>(area.bottom - top - (status_area.bottom - status_area.top));
    int bar_height = 0;
    if (const auto& message = view.message(); message.has_value())
    {
        const auto width = area.right - message_text_left(style) - style.message_margin;
        const auto text = text_height(fonts.text.get(), to_utf16(message->text), width);
        // A long message in a small window can need more than the space of the table.
        bar_height = std::min(message_bar_height(style, text), height);
    }
    const auto table_height = height - bar_height;
    constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(table, nullptr, 0, top, area.right, table_height, flags));
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(message_bar, nullptr, 0, top + table_height, area.right, bar_height, flags));
    // Windows would keep what is already drawn, but the text can wrap at other places.
    InvalidateRect(message_bar, nullptr, FALSE);
    const auto margin = style.button_margin;
    THROW_IF_WIN32_BOOL_FALSE(
        SetWindowPos(pause_button, nullptr, margin, margin, style.pause_button_width, style.button_height, flags));
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(interval_button, nullptr, style.pause_button_width + (3 * margin), margin,
                                           style.interval_button_width, style.button_height, flags));
}

void main_window::start_monitoring()
{
    const auto wake = [target = window](wake_attempt attempt) {
        const bool was_posted = PostMessageW(target, update_ready, 0, 0) != FALSE;
        // Otherwise the window would never learn that monitoring has stopped.
        FAIL_FAST_IF(!was_posted && attempt == wake_attempt::last);
        return was_posted;
    };
    worker = std::make_unique<monitoring_worker>(wake, api);
    change_session(session_change::start);
}

void main_window::change_session(session_change change)
{
    using enum session_change;
    switch (change)
    {
    case none:
        break;
    case start:
        worker->start(interval_choices.at(view.chosen_interval()).length);
        break;
    case end:
        worker->end_session();
        break;
    }
}

// Alt or the open menu chooses the first character.
static auto with_access_key(std::string_view text) -> std::wstring
{
    return L"&" + to_utf16(text);
}

void main_window::open_interval_menu() const
{
    const wil::unique_hmenu menu{CreatePopupMenu()};
    THROW_LAST_ERROR_IF_NULL(menu);
    for (std::size_t index = 0; index < interval_choices.size(); ++index)
    {
        THROW_IF_WIN32_BOOL_FALSE(AppendMenuW(menu.get(), MF_STRING, first_interval_command + index,
                                              with_access_key(interval_choices.at(index).text).c_str()));
    }
    const auto chosen = static_cast<UINT>(first_interval_command + view.chosen_interval());
    constexpr auto last = static_cast<UINT>(first_interval_command + interval_choices.size() - 1);
    THROW_IF_WIN32_BOOL_FALSE(CheckMenuRadioItem(menu.get(), first_interval_command, last, chosen, MF_BYCOMMAND));
    const auto button = area_of(interval_button);
    TPMPARAMS beside{.cbSize = sizeof(beside), .rcExclude = button};
    // A press through UI Automation first activates the button, but Windows delivers the press before the activation.
    // This handles the activation now, because it would close the menu.
    MSG unused{};
    PeekMessageW(&unused, nullptr, 0, 0, PM_NOREMOVE | PM_QS_INPUT);
    // Returns after the menu has closed, and possibly also the window. Fails if a menu is already open.
    TrackPopupMenuEx(menu.get(), TPM_VERTICAL, button.left, button.bottom, window, &beside);
}

static auto text_of(HWND window) -> std::wstring
{
    std::wstring text(static_cast<std::size_t>(GetWindowTextLengthW(window)), L'\0');
    const int length = GetWindowTextW(window, text.data(), static_cast<int>(text.size()) + 1);
    text.resize(static_cast<std::size_t>(length), L'\0');
    return text;
}

// Even the same text would raise an event for screen readers.
static void show_text(HWND window, const std::wstring& text)
{
    if (text_of(window) != text)
    {
        SetWindowTextW(window, text.c_str());
    }
}

void main_window::show_update()
{
    auto update = worker->take();
    bool is_new_message = false;
    if (update.observation)
    {
        is_new_message =
            view.observe(std::move(*update.observation),
                         {.has_problem = update.has_problem, .is_screen_reader_flag_set = read_screen_reader_flag()},
                         api.clock.now());
    }
    if (update.failure)
    {
        view.stop(*update.failure);
        is_new_message = true;
    }
    refresh();
    if (is_new_message)
    {
        NotifyWinEvent(EVENT_OBJECT_LIVEREGIONCHANGED, message_bar, OBJID_CLIENT, CHILDID_SELF);
    }
}

void main_window::refresh()
{
    // A menu can return after the window has closed.
    if (window == nullptr)
    {
        return;
    }
    show_rows();
    show_sorting();
    show_text(window, to_utf16(view.title()));
    show_text(pause_button, with_access_key(view.pause_command_text()));
    show_interval();
    show_message();
    show_text(status_line, to_utf16(view.status_text()));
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

void main_window::show_rows()
{
    const auto& rows = view.rows();
    const auto count = rows.size();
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
        const auto& row = rows.at(index);
        if (auto& last = shown_rows.at(index); last.mark != row.mark || last.cells != row.cells)
        {
            last = {.cells = row.cells, .mark = row.mark};
            SendMessageW(table, LVM_REDRAWITEMS, index, static_cast<LPARAM>(index));
        }
    }
}

void main_window::show_sorting() const
{
    show_text(table_label, to_utf16(view.table_name()));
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

void main_window::show_message() const
{
    // Each message has a text, so the hidden bar has none.
    const auto& message = view.message();
    const auto text = message.has_value() ? to_utf16(message->text) : std::wstring{};
    if (text_of(message_bar) == text)
    {
        return;
    }
    SetWindowTextW(message_bar, text.c_str());
    lay_out();
    ShowWindow(message_bar, message.has_value() ? SW_SHOWNA : SW_HIDE);
}

void main_window::show_interval() const
{
    const auto name = view.interval_command_text();
    const auto text = with_access_key(name) + L"  \u{25be}";
    if (text_of(interval_button) == text)
    {
        return;
    }
    // Before the text, whose change makes screen readers ask for the name.
    THROW_IF_FAILED(accessible_names->SetHwndPropStr(interval_button, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF,
                                                     PROPID_ACC_NAME, to_utf16(name).c_str()));
    SetWindowTextW(interval_button, text.c_str());
}

namespace
{
struct failure_cause
{
    HRESULT code;
    // UTF-8, because the manifest makes that the code page of the process.
    std::string text;
};
} // namespace

static auto cause_of(const std::exception_ptr& failure) noexcept -> failure_cause
{
    const auto describe_code = [](HRESULT code) {
        return failure_cause{.code = code, .text = std::system_category().message(code)};
    };
    try
    {
        std::rethrow_exception(failure);
    }
    catch (const std::system_error& error)
    {
        return {.code = HRESULT_FROM_WIN32(static_cast<DWORD>(error.code().value())), .text = error.what()};
    }
    catch (const wil::ResultException& error)
    {
        // Its own text is for a log, with source files and addresses.
        return describe_code(error.GetErrorCode());
    }
    catch (const std::exception& error)
    {
        return {.code = wil::ResultFromCaughtException(), .text = error.what()};
    }
    catch (...)
    {
        return describe_code(wil::ResultFromCaughtException());
    }
}

auto describe_failure(const std::exception_ptr& failure, bool has_started) -> std::wstring
{
    const auto [code, text] = cause_of(failure);
    return std::format(L"ProcessScope {}.\n\nCause: {}\nError code: {:#010x}",
                       has_started ? L"has to close because of an error" : L"could not start", to_utf16(text),
                       static_cast<std::uint32_t>(code));
}
