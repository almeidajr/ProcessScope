// Before the other headers, so that they define PROPID_ACC_NAME. No library contains it.
#include <initguid.h> // IWYU pragma: keep

#include "main_window.h"
#include "monitoring.h"
#include "monitoring_view.h"
#include "monitoring_worker.h"
#include "process_table.h"
#include "system_theme.h"
#include "window_helpers.h"
#include "window_messages.h"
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
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wil/win32_helpers.h>

static constexpr auto class_name = L"ProcessScope";

main_window::main_window(monitoring_api source, message_handler first_handler)
    : main_window{std::move(source), std::move(first_handler), {}}
{
}

main_window::main_window(monitoring_api source, message_handler first_handler, settings_reader windows_settings)
    : api{std::move(source)}, handler{std::move(first_handler)}, reader{std::move(windows_settings)}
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
                    ACCEL{.fVirt = FVIRTKEY | FCONTROL, .key = 'F', .cmd = go_to_filter_box},
                    ACCEL{.fVirt = FVIRTKEY | FCONTROL, .key = 'C', .cmd = copy_selected_row}};
    const wil::unique_haccel shortcuts{CreateAcceleratorTableW(keys.data(), static_cast<int>(keys.size()))};
    THROW_LAST_ERROR_IF_NULL(shortcuts);
    // In the filter box, Ctrl+C belongs to its text.
    keys.back() = {.fVirt = FVIRTKEY, .key = VK_DOWN, .cmd = go_to_table};
    const wil::unique_haccel box_shortcuts{CreateAcceleratorTableW(keys.data(), static_cast<int>(keys.size()))};
    THROW_LAST_ERROR_IF_NULL(box_shortcuts);
    ShowWindow(window, show_command);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        auto* const active = message.hwnd == filter_box ? box_shortcuts.get() : shortcuts.get();
        // IsDialogMessageW handles Tab, Enter, Esc and the underlined characters of the buttons.
        if (TranslateAcceleratorW(window, active, &message) == 0 && IsDialogMessageW(window, &message) == FALSE)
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

static void fill_background(HWND window, HDC canvas, COLORREF color)
{
    RECT area{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(window, &area));
    FillRect(canvas, &area, brush_for(canvas, color));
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

static auto settings_from(const windows_appearance& appearance, unsigned display_dpi) -> style_settings
{
    return {.display_dpi = display_dpi,
            .text_percent = appearance.text_percent,
            .mode = appearance.mode,
            .has_dark_theme = appearance.has_dark_theme};
}

// Takes the WPARAM of WM_COMMAND.
static auto command_of(WPARAM wparam) -> WORD
{
    if (wparam == MAKEWPARAM(filter_box_number, EN_CHANGE))
    {
        return apply_typed_filter;
    }
    // Enter in the filter box arrives with the number of the box, like its notifications, but without their code.
    return wparam == filter_box_number ? go_to_table : LOWORD(wparam);
}

auto main_window::handle_message(UINT message, WPARAM wparam, LPARAM lparam) -> std::optional<LRESULT>
{
    if (message == WM_DESTROY)
    {
        theme = nullptr;
        // Waits for a running capture.
        worker = nullptr;
        for (auto* const control : {interval_button, filter_box})
        {
            accessible_names->ClearHwndProps(control, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF, &PROPID_ACC_NAME,
                                             1);
        }
        accessible_names->ClearHwndProps(message_bar, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF,
                                         &LiveSetting_Property_GUID, 1);
        PostQuitMessage(EXIT_SUCCESS);
        return 0;
    }
    if (const auto result = handler ? handler(message, wparam, lparam) : std::nullopt; result.has_value())
    {
        return result;
    }
    if (theme)
    {
        theme->inspect(message, wparam);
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
    case settings_changed:
        if (const auto previous =
                std::exchange(settings, settings_from(reader.read_appearance(), settings.display_dpi));
            settings.text_percent != previous.text_percent)
        {
            apply_style(area_of(window));
        }
        style.colors = choose_style(settings).colors;
        // Even in the same mode, because one contrast theme can replace another.
        apply_colors();
        return 0;
    case WM_SYSCOLORCHANGE:
        // Can arrive before WM_CREATE has created the controls.
        if (table)
        {
            for (auto* const control : {table->handle(), status_line})
            {
                SendMessageW(control, message, wparam, lparam);
            }
        }
        return std::nullopt;
    case WM_ACTIVATE:
        remember_focus(window);
        return std::nullopt;
    case WM_SETFOCUS:
        restore_focus(window, table->handle());
        return 0;
    case WM_ERASEBKGND:
        fill_background(window, std::bit_cast<HDC>(wparam), background_of(style));
        return TRUE;
    case WM_CTLCOLOREDIT:
        SetTextColor(std::bit_cast<HDC>(wparam), text_color_of(style));
        SetBkColor(std::bit_cast<HDC>(wparam), background_of(style));
        [[fallthrough]];
    case WM_CTLCOLORBTN:
        // For a button, the background around it.
        return std::bit_cast<LRESULT>(brush_for(std::bit_cast<HDC>(wparam), background_of(style)));
    case WM_DRAWITEM:
        draw_message(*std::bit_cast<const DRAWITEMSTRUCT*>(lparam));
        return TRUE;
    case WM_NOTIFY:
        // The table can already notify the window while it is being created.
        return table ? table->answer(lparam) : std::nullopt;
    case WM_COMMAND:
        return handle_command(command_of(wparam));
    case WM_CONTEXTMENU:
        // The table also asks for its header.
        if (std::bit_cast<HWND>(wparam) != table->handle())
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
        view.hold_rows(api.clock.now());
        refresh();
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
    case apply_typed_filter:
        apply_filter();
        return 0;
    case go_to_filter_box:
        SendMessageW(filter_box, EM_SETSEL, 0, -1);
        SetFocus(filter_box);
        return 0;
    case IDCANCEL:
        // Esc arrives as this command from every control.
        if (GetFocus() != filter_box)
        {
            return std::nullopt;
        }
        SetWindowTextW(filter_box, L"");
        [[fallthrough]];
    case go_to_table:
        SetFocus(table->handle());
        return 0;
    case pause_or_resume_command:
        change_session(view.pause_or_resume(api.clock.now()));
        refresh();
        return 0;
    case choose_interval_command:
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

void main_window::apply_filter()
{
    const auto announcement = view.filter_by(to_utf8(text_of(filter_box)), api.clock.now());
    refresh();
    if (announcement.has_value())
    {
        announce(window, to_utf16(*announcement));
    }
}

void main_window::open_table_menu(LPARAM lparam)
{
    view.set_menu_open(true, api.clock.now());
    refresh();
    const auto command = table->open_menu(lparam);
    view.set_menu_open(false, api.clock.now());
    refresh();
    handle_command(command);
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

static auto create_button(HWND parent, WORD command) -> HWND
{
    // In its own group, so that the arrow keys do not move the focus.
    auto* const button = create_control(parent, WC_BUTTONW, WS_GROUP | WS_TABSTOP);
    SetWindowLongPtrW(button, GWLP_ID, command);
    return button;
}

static void set_accessible_name(IAccPropServices& names, HWND control, std::string_view name)
{
    THROW_IF_FAILED(names.SetHwndPropStr(control, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF, PROPID_ACC_NAME,
                                         to_utf16(name).c_str()));
}

void main_window::create_controls()
{
    constexpr INITCOMMONCONTROLSEX classes{.dwSize = sizeof(classes), .dwICC = ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES};
    THROW_IF_WIN32_BOOL_FALSE(InitCommonControlsEx(&classes));
    pause_button = create_button(window, pause_or_resume_command);
    interval_button = create_button(window, choose_interval_command);
    filter_box = create_control(window, WC_EDITW, WS_GROUP | WS_TABSTOP | ES_AUTOHSCROLL);
    SetWindowLongPtrW(filter_box, GWLP_ID, filter_box_number);
    // The theme of Windows draws the border only for this style.
    SetWindowLongPtrW(filter_box, GWL_EXSTYLE, WS_EX_CLIENTEDGE);
    SendMessageW(filter_box, EM_SETCUEBANNER, TRUE, std::bit_cast<LPARAM>(to_utf16(filter_box_hint).c_str()));
    set_accessible_name(*accessible_names, filter_box, filter_box_text);
    table = std::make_unique<process_table>(window, view, style);
    status_line = create_control(window, STATUSCLASSNAMEW, SBARS_SIZEGRIP);
    message_bar = create_control(window, WC_STATICW, SS_OWNERDRAW | SS_NOPREFIX);
    ShowWindow(message_bar, SW_HIDE);
    VARIANT polite{};
    THROW_IF_FAILED(InitVariantFromInt32(Polite, &polite));
    THROW_IF_FAILED(accessible_names->SetHwndProp(message_bar, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF,
                                                  LiveSetting_Property_GUID, polite));
    refresh();
}

void main_window::open_at_default_size()
{
    settings = settings_from(reader.read_appearance(), GetDpiForWindow(window));
    const auto initial = choose_style(settings);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    THROW_IF_WIN32_BOOL_FALSE(GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor));
    const auto& screen = monitor.rcWork;
    // Windows has chosen a position for another size.
    const auto chosen = area_of(window);
    apply_style({.left = screen.left,
                 .top = screen.top,
                 .right = std::min(screen.left + initial.window_width, screen.right),
                 .bottom = std::min(screen.top + initial.window_height, screen.bottom)});
    // With large text, the window is now larger than its default size.
    const auto area = area_of(window);
    const auto left =
        std::clamp(chosen.left, screen.left, std::max(screen.left, screen.right - area.right + area.left));
    const auto top = std::clamp(chosen.top, screen.top, std::max(screen.top, screen.bottom - area.bottom + area.top));
    THROW_IF_WIN32_BOOL_FALSE(
        SetWindowPos(window, nullptr, left, top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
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
    style = choose_style(settings);
    fonts.icons = create_font(style.icons);
    auto text = create_font(style.text);
    auto numbers = create_font(style.numbers);
    for (auto* const control : {pause_button, interval_button, filter_box, status_line})
    {
        SendMessageW(control, WM_SETFONT, std::bit_cast<WPARAM>(text.get()), TRUE);
    }
    table->apply_style(style, {.text = text.get(), .numbers = numbers.get()});
    // The controls have used the previous fonts until now.
    fonts.text = std::move(text);
    fonts.numbers = std::move(numbers);
    // The status line does not grow with its font.
    SendMessageW(status_line, SB_SETMINHEIGHT, static_cast<WPARAM>(style.status_line_height), 0);
    lay_out();
    // Also makes the window larger if it is now below its smallest size.
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window, nullptr, area.left, area.top, area.right - area.left,
                                           area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE));
}

void main_window::apply_colors() const
{
    const bool is_dark = style.colors.mode == color_mode::dark;
    for (auto* const control : {pause_button, interval_button})
    {
        set_control_theme(control, style.colors.mode);
    }
    set_bar_theme(status_line, is_dark);
    set_bar_theme(filter_box, is_dark);
    table->apply_colors(style.colors);
    set_menu_theme(is_dark);
    const BOOL has_dark_title = is_dark ? TRUE : FALSE;
    // Only the title bar keeps the other colors if this fails.
    LOG_IF_FAILED(
        DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &has_dark_title, sizeof(has_dark_title)));
    // At once, so that no part keeps the other colors for longer.
    constexpr UINT everything = RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW;
    THROW_IF_WIN32_BOOL_FALSE(RedrawWindow(window, nullptr, nullptr, everything));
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

static auto height_of(HWND window) -> int
{
    const auto area = area_of(window);
    return area.bottom - area.top;
}

static auto to_rect(const control_area& area) -> RECT
{
    return {.left = area.left, .top = area.top, .right = area.left + area.width, .bottom = area.top + area.height};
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

    const auto [icon, text] = arrange_message(style, {.width = drawing.rcItem.right, .height = drawing.rcItem.bottom},
                                              line_height(fonts.text.get()));
    auto place = to_rect(icon);
    const auto previous = wil::SelectObject(canvas, fonts.icons.get());
    SetTextColor(canvas, foreground_or_system(look.icon_color));
    DrawTextW(canvas, to_utf16(look.icon).c_str(), -1, &place, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);

    place = to_rect(text);
    SelectObject(canvas, fonts.text.get());
    SetTextColor(canvas, text_color_of(style));
    DrawTextW(canvas, to_utf16(message->text).c_str(), -1, &place, message_format);
}

void main_window::limit_size(MINMAXINFO& limits) const
{
    constexpr int rows = 3;
    const auto [width, height] = smallest_client_area(style, {.status_line = height_of(status_line),
                                                              .message_text = line_height(fonts.text.get()),
                                                              .table_rows = table->height_of(rows)});
    RECT frame{.left = 0, .top = 0, .right = width, .bottom = height};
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
    RECT client{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(window, &client));
    measured_heights heights{.status_line = height_of(status_line), .message_text = std::nullopt};
    if (const auto& message = view.message(); message.has_value())
    {
        heights.message_text =
            text_height(fonts.text.get(), to_utf16(message->text), message_text_width(style, client.right));
    }
    const auto layout = arrange_controls(style, {.width = client.right, .height = client.bottom}, heights);
    for (const auto& [control, area] :
         {std::pair{table->handle(), layout.table}, std::pair{message_bar, layout.message_bar},
          std::pair{pause_button, layout.pause_button}, std::pair{interval_button, layout.interval_button},
          std::pair{filter_box, layout.filter_box}})
    {
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(control, nullptr, area.left, area.top, area.width, area.height,
                                               SWP_NOZORDER | SWP_NOACTIVATE));
    }
    // Windows would keep what is already drawn, but the text can wrap at other places.
    InvalidateRect(message_bar, nullptr, FALSE);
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

void main_window::show_update()
{
    auto update = worker->take();
    bool is_new_message = false;
    if (update.observation)
    {
        is_new_message = view.observe(
            std::move(*update.observation),
            {.has_problem = update.has_problem, .is_screen_reader_flag_set = reader.is_screen_reader_flag_set()},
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
    table->show();
    show_text(window, to_utf16(view.title()));
    show_text(pause_button, with_access_key(view.pause_command_text()));
    show_interval();
    show_message();
    show_text(status_line, to_utf16(view.status_text()));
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
    set_accessible_name(*accessible_names, interval_button, name);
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
