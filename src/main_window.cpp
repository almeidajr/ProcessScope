#include "main_window.h"
#include "monitoring.h"
#include "monitoring_view.h"
#include "monitoring_worker.h"

// CommCtrl.h does not include what it needs.
#include <Windows.h>

#include <CommCtrl.h>
#include <algorithm>
#include <array>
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
// Sent for each input in the table, with its message and LPARAM. Dialog functions use the first WM_USER numbers.
static constexpr UINT table_input = WM_USER + 100;
// Commands. The first numbers belong to standard buttons.
static constexpr WORD update_row_order = 100;
static constexpr UINT_PTR input_reporter = 1;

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
    ACCEL update_key{.fVirt = FVIRTKEY, .key = VK_F5, .cmd = update_row_order};
    const wil::unique_haccel shortcuts{CreateAcceleratorTableW(&update_key, 1)};
    THROW_LAST_ERROR_IF_NULL(shortcuts);
    ShowWindow(window, show_command);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        if (TranslateAcceleratorW(window, shortcuts.get(), &message) == 0)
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

auto main_window::handle_message(UINT message, WPARAM wparam, LPARAM lparam) -> std::optional<LRESULT>
{
    if (message == WM_DESTROY)
    {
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
        start_monitoring();
        return 0;
    case WM_SIZE:
        if (wparam != SIZE_MINIMIZED)
        {
            lay_out();
        }
        return 0;
    case WM_SETFOCUS:
        SetFocus(table);
        return 0;
    case WM_NOTIFY:
        return handle_notification(lparam);
    case WM_COMMAND:
        if (LOWORD(wparam) != update_row_order)
        {
            return std::nullopt;
        }
        view.move_rows(std::chrono::steady_clock::now());
        show_rows();
        return 0;
    case table_input:
        handle_table_input(static_cast<UINT>(wparam), lparam);
        return 0;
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

// Stands for no row in a result, and for all rows when setting a state.
static constexpr LRESULT no_row = -1;

static auto find_typed_name(const monitoring_view& view, const NMLVFINDITEMW& search) -> LRESULT
{
    constexpr UINT by_text = LVFI_STRING | LVFI_PARTIAL;
    if ((search.lvfi.flags & by_text) == 0)
    {
        return no_row;
    }
    const auto row = view.find_name(to_utf8(search.lvfi.psz), static_cast<std::size_t>(std::max(search.iStart, 0)));
    return row ? static_cast<LRESULT>(*row) : no_row;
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
    if (header.hwndFrom != table)
    {
        return std::nullopt;
    }
    switch (header.code)
    {
    case LVN_GETDISPINFOW:
        fill_cell(view.rows(), std::bit_cast<NMLVDISPINFOW*>(lparam)->item);
        return 0;
    case LVN_COLUMNCLICK:
        view.sort_by(static_cast<table_column>(std::bit_cast<const NMLISTVIEW*>(lparam)->iSubItem),
                     std::chrono::steady_clock::now());
        show_rows();
        show_sorting();
        return 0;
    case LVN_ITEMCHANGED:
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
    if (view.hold_rows(std::chrono::steady_clock::now()))
    {
        show_status();
    }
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

static auto create_control(HWND parent, const wchar_t* type, DWORD style) -> HWND
{
    return THROW_LAST_ERROR_IF_NULL(CreateWindowExW(0, type, nullptr, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, parent,
                                                    nullptr, wil::GetModuleInstanceHandle(), nullptr));
}

static auto table_header(HWND table) -> HWND
{
    return std::bit_cast<HWND>(SendMessageW(table, LVM_GETHEADER, 0, 0));
}

void main_window::create_controls()
{
    constexpr INITCOMMONCONTROLSEX classes{.dwSize = sizeof(classes), .dwICC = ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES};
    THROW_IF_WIN32_BOOL_FALSE(InitCommonControlsEx(&classes));
    // Screen readers take the name of the table from the text control created just before it.
    table_label = create_control(window, WC_STATICW, 0);
    ShowWindow(table_label, SW_HIDE);
    table = create_control(window, WC_LISTVIEWW,
                           WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_SINGLESEL);
    SendMessageW(table, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT);
    status_line = create_control(window, STATUSCLASSNAMEW, SBARS_SIZEGRIP);
    show_status();

    static constexpr std::array<int, table_headings.size()> widths{360, 80, 80, 140, 140};
    for (std::size_t index = 0; index < table_headings.size(); ++index)
    {
        const auto& heading = table_headings.at(index);
        auto text = to_utf16(heading.text);
        LVCOLUMNW column{};
        column.mask = LVCF_FMT | LVCF_WIDTH | LVCF_TEXT;
        column.fmt = heading.is_right_aligned ? LVCFMT_RIGHT : LVCFMT_LEFT;
        column.cx = widths.at(index);
        column.pszText = text.data();
        THROW_LAST_ERROR_IF(SendMessageW(table, LVM_INSERTCOLUMNW, index, std::bit_cast<LPARAM>(&column)) == -1);
    }
    show_sorting();
    for (auto* const control : {table, table_header(table)})
    {
        THROW_IF_WIN32_BOOL_FALSE(SetWindowSubclass(control, &report_input, input_reporter, 0));
    }
}

void main_window::lay_out() const
{
    // The status line places itself.
    SendMessageW(status_line, WM_SIZE, 0, 0);
    RECT status_area{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(status_line, &status_area));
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
        show_status();
    }
    if (update.failure)
    {
        THROW_WIN32(ERROR_UNHANDLED_EXCEPTION);
    }
}

static void move_state(HWND table, UINT state, std::optional<std::size_t> row)
{
    LVITEMW item{};
    item.state = row ? state : 0;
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

void main_window::show_rows() const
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
    if (count > 0)
    {
        SendMessageW(table, LVM_REDRAWITEMS, 0, static_cast<LPARAM>(count - 1));
    }
}

void main_window::show_sorting() const
{
    SetWindowTextW(table_label, to_utf16(view.table_name()).c_str());
    const auto& [sorted, is_descending] = view.sorting();
    auto* const header = table_header(table);
    for (std::size_t index = 0; index < table_headings.size(); ++index)
    {
        HDITEMW item{};
        item.mask = HDI_FORMAT;
        SendMessageW(header, HDM_GETITEMW, index, std::bit_cast<LPARAM>(&item));
        const unsigned arrow = is_descending ? HDF_SORTDOWN : HDF_SORTUP;
        const auto without_arrow = static_cast<unsigned>(item.fmt) & ~unsigned{HDF_SORTDOWN | HDF_SORTUP};
        item.fmt = static_cast<int>(index == std::to_underlying(sorted) ? without_arrow | arrow : without_arrow);
        SendMessageW(header, HDM_SETITEMW, index, std::bit_cast<LPARAM>(&item));
    }
}

void main_window::show_status() const
{
    SetWindowTextW(status_line, to_utf16(view.status_text()).c_str());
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
