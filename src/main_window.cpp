#include "main_window.h"
#include "monitoring.h"
#include "monitoring_view.h"
#include "monitoring_worker.h"
#include "system_theme.h"
#include "window_style.h"

// CommCtrl.h does not include what it needs.
#include <Windows.h>

#include <CommCtrl.h>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <format>
#include <memory>
#include <optional>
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
// Posted without data when the worker has an update.
static constexpr UINT update_ready = WM_APP;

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

main_window::main_window(monitoring_api api, message_handler handler)
    : api{std::move(api)}, handler{std::move(handler)}, view{*std::chrono::current_zone()}
{
    auto* const instance = wil::GetModuleInstanceHandle();
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = &procedure;
    window_class.hInstance = instance;
    // Windows also takes the small icon from this resource.
    window_class.hIcon = LoadIconW(instance, L"app_icon");
    THROW_LAST_ERROR_IF_NULL(window_class.hIcon);
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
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
    ShowWindow(window, show_command);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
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
    // Null for messages that arrive before WM_NCCREATE.
    auto* const self = std::bit_cast<main_window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    const auto result = self == nullptr ? std::nullopt : self->try_handle(message, wparam, lparam);
    if (message == WM_NCDESTROY && self != nullptr)
    {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->window = nullptr;
    }
    return result ? *result : DefWindowProcW(window, message, wparam, lparam);
}

auto main_window::try_handle(UINT message, WPARAM wparam, LPARAM lparam) noexcept -> std::optional<LRESULT>
try
{
    // After a failure, only the shutdown step still runs.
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

static auto area_of(HWND window) -> RECT
{
    RECT area{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(window, &area));
    return area;
}

auto main_window::handle_message(UINT message, WPARAM wparam, LPARAM lparam) -> std::optional<LRESULT>
{
    if (message == WM_DESTROY)
    {
        theme = nullptr;
        // Waits for a running capture.
        worker = nullptr;
        PostQuitMessage(EXIT_SUCCESS);
        return 0;
    }
    if (const auto result = handler ? handler(message, wparam, lparam) : std::nullopt)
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
    case WM_SETFOCUS:
        SetFocus(table);
        return 0;
    case WM_NOTIFY:
        return handle_notification(lparam);
    case update_ready:
        show_update();
        return 0;
    default:
        return std::nullopt;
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

static auto draw_cell(const NMLVCUSTOMDRAW& drawing, HFONT text, HFONT numbers) -> LRESULT
{
    switch (drawing.nmcd.dwDrawStage)
    {
    case CDDS_PREPAINT:
    case CDDS_ITEMPREPAINT:
        // Asks for the rows and then for their cells. CDRF_NOTIFYSUBITEMDRAW has the same value.
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM:
        SelectObject(drawing.nmcd.hdc,
                     static_cast<table_column>(drawing.iSubItem) == table_column::name ? text : numbers);
        return CDRF_NEWFONT;
    default:
        return CDRF_DODEFAULT;
    }
}

auto main_window::handle_notification(LPARAM lparam) const -> std::optional<LRESULT>
{
    const auto& header = *std::bit_cast<const NMHDR*>(lparam);
    if (header.hwndFrom == table && header.code == LVN_GETDISPINFOW)
    {
        fill_cell(view.rows(), std::bit_cast<NMLVDISPINFOW*>(lparam)->item);
        return 0;
    }
    if (header.hwndFrom == table && header.code == NM_CUSTOMDRAW)
    {
        return draw_cell(*std::bit_cast<const NMLVCUSTOMDRAW*>(lparam), text_font.get(), number_font.get());
    }
    return std::nullopt;
}

static auto create_control(HWND parent, const wchar_t* type, DWORD style) -> HWND
{
    return THROW_LAST_ERROR_IF_NULL(CreateWindowExW(0, type, nullptr, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, parent,
                                                    nullptr, wil::GetModuleInstanceHandle(), nullptr));
}

void main_window::create_controls()
{
    constexpr INITCOMMONCONTROLSEX classes{.dwSize = sizeof(classes), .dwICC = ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES};
    THROW_IF_WIN32_BOOL_FALSE(InitCommonControlsEx(&classes));
    table = create_control(window, WC_LISTVIEWW,
                           WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_SINGLESEL);
    SendMessageW(table, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT);
    status_line = create_control(window, STATUSCLASSNAMEW, SBARS_SIZEGRIP);
    SetWindowTextW(status_line, to_utf16(view.status_text()).c_str());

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
}

void main_window::open_at_default_size()
{
    settings = {.display_dpi = GetDpiForWindow(window), .text_percent = theme->text_percent()};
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

// Uses the settings for everything in the window, and moves the window to the area.
void main_window::apply_style(const RECT& area)
{
    const auto previous = std::exchange(style, choose_style(settings));
    number_font = create_font(style.numbers);
    auto font = create_font(style.text);
    for (auto* const control : {table, status_line})
    {
        SendMessageW(control, WM_SETFONT, std::bit_cast<WPARAM>(font.get()), TRUE);
    }
    // The controls have used the previous font until now.
    text_font = std::move(font);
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

void main_window::limit_size(MINMAXINFO& limits) const
{
    // The list adds one row, which leaves room for a horizontal scroll bar.
    constexpr WPARAM rows = 3;
    const auto table_size = SendMessageW(table, LVM_APPROXIMATEVIEWRECT, rows, MAKELPARAM(-1, -1));
    const auto status_area = area_of(status_line);
    RECT frame{};
    frame.bottom = HIWORD(table_size) + status_area.bottom - status_area.top;
    THROW_IF_WIN32_BOOL_FALSE(AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, settings.display_dpi));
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
    const auto height = area.bottom - (status_area.bottom - status_area.top);
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(table, nullptr, 0, 0, area.right, height, SWP_NOZORDER | SWP_NOACTIVATE));
}

void main_window::start_monitoring()
{
    const auto wake = [target = window](wake_attempt attempt) {
        const bool was_posted = PostMessageW(target, update_ready, 0, 0) != FALSE;
        // Otherwise the window would never learn that monitoring has stopped.
        FAIL_FAST_IF(!was_posted && attempt == wake_attempt::last);
        return was_posted;
    };
    constexpr std::chrono::seconds interval{1};
    worker = std::make_unique<monitoring_worker>(wake, api);
    worker->start(interval);
}

void main_window::show_update()
{
    auto update = worker->take();
    if (update.observation)
    {
        view.observe(std::move(*update.observation), std::chrono::steady_clock::now());
        show_rows();
        SetWindowTextW(status_line, to_utf16(view.status_text()).c_str());
    }
    if (update.failure)
    {
        THROW_WIN32(ERROR_UNHANDLED_EXCEPTION);
    }
}

void main_window::show_rows() const
{
    const auto count = view.rows().size();
    const auto shown = static_cast<std::size_t>(SendMessageW(table, LVM_GETITEMCOUNT, 0, 0));
    // LVM_SETITEMCOUNT would raise a focus event. Only one of the loops has work to do.
    for (const auto row : std::views::iota(count, std::max(count, shown)) | std::views::reverse)
    {
        SendMessageW(table, LVM_DELETEITEM, row, 0);
    }
    for (const auto row : std::views::iota(std::min(count, shown), count))
    {
        LVITEMW item{};
        item.iItem = static_cast<int>(row);
        THROW_LAST_ERROR_IF(SendMessageW(table, LVM_INSERTITEMW, 0, std::bit_cast<LPARAM>(&item)) == -1);
    }
    if (count > 0)
    {
        SendMessageW(table, LVM_REDRAWITEMS, 0, static_cast<LPARAM>(count - 1));
    }
}

static auto error_code(const std::exception_ptr& failure) noexcept -> HRESULT
{
    try
    {
        std::rethrow_exception(failure);
    }
    catch (const std::system_error& error)
    {
        return HRESULT_FROM_WIN32(static_cast<DWORD>(error.code().value()));
    }
    catch (...)
    {
        return wil::ResultFromCaughtException();
    }
}

auto describe_failure(const std::exception_ptr& failure) -> std::wstring
{
    return std::format(L"ProcessScope has to close because of an error.\n\nError code: {:#010x}",
                       static_cast<std::uint32_t>(error_code(failure)));
}
