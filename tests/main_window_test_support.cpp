#include "main_window_test_support.h"

#include "capture_failure.h"
#include "collection.h"
#include "main_window.h"
#include "monitoring.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include "stepped_engine.h"
#include "system_theme.h"
#include "window_messages.h"
#include "window_style.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>

#include <CommCtrl.h>
#include <UIAutomationClient.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <format>
#include <initializer_list>
#include <optional>
#include <ranges>
#include <semaphore>
#include <string>
#include <string_view>
#include <strsafe.h>
#include <utility>
#include <vector>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wil/windowing.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <wtypesbase.h>

using namespace std::chrono_literals;

auto process(std::uint32_t pid, std::string name, std::int64_t used_ticks) -> process_row
{
    constexpr std::uint64_t mib = 1048576;
    return {.info = {.pid = pid, .executable = std::move(name)},
            .memory = process_memory{.working_set = mib, .private_bytes = 2 * mib},
            .creation_time = pid,
            .user_time = used_ticks,
            .kernel_time = 0};
}

auto snapshot_of(std::initializer_list<process_row> rows) -> collected_snapshot
{
    return {.rows = vector_of(rows)};
}

auto quiet_api() -> monitoring_api
{
    return {.capture = [] { return snapshot_of({}); }};
}

auto fixed_settings() -> settings_reader
{
    return {.read_appearance = [] { return windows_appearance{}; }, .is_screen_reader_flag_set = [] { return false; }};
}

void ignore_real_input(HWND window)
{
    constexpr BYTE opaque = 255;
    SetWindowLongPtrW(window, GWL_EXSTYLE, WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    THROW_IF_WIN32_BOOL_FALSE(SetLayeredWindowAttributes(window, 0, opaque, LWA_ALPHA));
}

auto pixels_of(HWND window, const std::vector<POINT>& points) -> std::vector<COLORREF>
{
    RECT area{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(window, &area));
    const auto width = area.right - area.left;
    const auto height = area.bottom - area.top;
    const auto screen = wil::GetDC(nullptr);
    const wil::unique_hdc memory{CreateCompatibleDC(screen.get())};
    const wil::unique_hbitmap bitmap{CreateCompatibleBitmap(screen.get(), width, height)};
    const auto selected = wil::SelectObject(memory.get(), bitmap.get());
    THROW_IF_WIN32_BOOL_FALSE(PrintWindow(window, memory.get(), 0));
    std::vector<COLORREF> colors;
    colors.reserve(points.size());
    for (const auto& [x, y] : points)
    {
        colors.push_back(GetPixel(memory.get(), x, y));
    }
    return colors;
}

auto center_pixel(HWND window) -> COLORREF
{
    RECT area{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(window, &area));
    return pixels_of(window, vector_of<POINT>({{.x = (area.right - area.left) / 2, .y = (area.bottom - area.top) / 2}}))
        .front();
}

auto element_of(HWND window) -> wil::com_ptr<IUIAutomationElement>
{
    const auto automation = wil::CoCreateInstance<CUIAutomation8, IUIAutomation>(CLSCTX_INPROC_SERVER);
    wil::com_ptr<IUIAutomationElement> element;
    THROW_IF_FAILED(automation->ElementFromHandle(window, &element));
    return element;
}

auto accessible_name(HWND window) -> wil::unique_bstr
{
    wil::unique_bstr name;
    THROW_IF_FAILED(element_of(window)->get_CurrentName(&name));
    return name;
}

auto child(HWND window, const wchar_t* type) -> HWND
{
    return THROW_LAST_ERROR_IF_NULL(FindWindowExW(window, nullptr, type, nullptr));
}

auto pause_button(HWND window) -> HWND
{
    return child(window, WC_BUTTONW);
}

auto interval_button(HWND window) -> HWND
{
    return THROW_LAST_ERROR_IF_NULL(FindWindowExW(window, pause_button(window), WC_BUTTONW, nullptr));
}

auto filter_box(HWND window) -> HWND
{
    return child(window, WC_EDITW);
}

auto control_text(HWND window) -> std::wstring
{
    std::wstring text(longest_text, L'\0');
    const int length = GetWindowTextW(window, text.data(), static_cast<int>(longest_text));
    text.resize(static_cast<std::size_t>(length), L'\0');
    return text;
}

auto cell(HWND table, std::pair<int, int> row_and_column) -> std::wstring
{
    std::wstring text(longest_text, L'\0');
    LVITEMW item{};
    item.iSubItem = row_and_column.second;
    item.pszText = text.data();
    item.cchTextMax = static_cast<int>(longest_text);
    const auto length =
        SendMessageW(table, LVM_GETITEMTEXTW, static_cast<WPARAM>(row_and_column.first), std::bit_cast<LPARAM>(&item));
    text.resize(static_cast<std::size_t>(length), L'\0');
    return text;
}

auto cells(HWND table) -> std::vector<std::vector<std::wstring>>
{
    std::vector<std::vector<std::wstring>> rows;
    const auto count = static_cast<int>(SendMessageW(table, LVM_GETITEMCOUNT, 0, 0));
    for (const int row : std::views::iota(0, count))
    {
        auto& texts = rows.emplace_back();
        for (const int column : columns)
        {
            texts.push_back(cell(table, {row, column}));
        }
    }
    return rows;
}

auto row_of(std::initializer_list<std::wstring> texts) -> std::vector<std::wstring>
{
    return vector_of(texts);
}

auto is_signalled_while_answering(std::counting_semaphore<>& signal) -> bool
{
    constexpr auto pause = 10ms;
    for ([[maybe_unused]] const auto attempt : std::views::iota(0, deadline / pause))
    {
        MSG unused{};
        PeekMessageW(&unused, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        if (signal.try_acquire_for(pause))
        {
            return true;
        }
    }
    return false;
}

void count_draw(std::array<int, 4>& draws, LPARAM lparam)
{
    if (std::bit_cast<const NMHDR*>(lparam)->code != NM_CUSTOMDRAW)
    {
        return;
    }
    if (const auto& drawing = *std::bit_cast<const NMCUSTOMDRAW*>(lparam);
        drawing.dwDrawStage == CDDS_ITEMPREPAINT && drawing.dwItemSpec < draws.size())
    {
        ++draws.at(drawing.dwItemSpec);
    }
}

void change_appearance(stepped_window& target, const windows_appearance& changed)
{
    target.appearance = changed;
    SendMessageW(target.window.handle(), settings_changed, 0, 0);
}

void set_mode(stepped_window& target, color_mode mode)
{
    const windows_appearance current = target.appearance;
    change_appearance(target, {.text_percent = current.text_percent, .mode = mode, .has_dark_theme = true});
}

void set_colors(stepped_window& target, bool is_dark)
{
    set_mode(target, is_dark ? color_mode::dark : color_mode::light);
}

void wait_until_shown(stepped_window& target)
{
    PostMessageW(target.window.handle(), test_message, 0, 0);
    ASSERT_TRUE(is_signalled(target.handled));
}

auto control_area(HWND window) -> RECT
{
    RECT area{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(window, &area));
    return area;
}

auto height_of(HWND window) -> LONG
{
    const auto area = control_area(window);
    return area.bottom - area.top;
}

void change_display_scale(HWND window, WORD dpi, RECT suggested)
{
    SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), std::bit_cast<LPARAM>(&suggested));
}

auto message_bar(HWND window) -> HWND
{
    // The first static control names the table.
    auto* const label = child(window, WC_STATICW);
    auto* const bar = THROW_LAST_ERROR_IF_NULL(FindWindowExW(window, label, WC_STATICW, nullptr));
    return IsWindowVisible(bar) != FALSE ? bar : nullptr;
}

auto failed() -> collection_result
{
    // STATUS_INFO_LENGTH_MISMATCH.
    constexpr std::int32_t status = -1'073'741'820;
    return std::unexpected(
        collection_failure{.native = native_failure{.operation = native_operation::retry_exhaustion, .status = status},
                           .fallback = no_snapshot});
}

void resize(HWND window, SIZE size)
{
    constexpr UINT flags = SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE;
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window, nullptr, 0, 0, size.cx, size.cy, flags));
}

auto row_area(HWND table, int row) -> RECT
{
    RECT area{};
    area.left = LVIR_BOUNDS;
    SendMessageW(table, LVM_GETITEMRECT, static_cast<WPARAM>(row), std::bit_cast<LPARAM>(&area));
    return area;
}

auto many_processes() -> collected_snapshot
{
    constexpr std::uint32_t last = 100;
    collected_snapshot processes;
    for (const auto pid : std::views::iota(1U, last))
    {
        processes.rows.push_back(process(pid, "a", 0));
    }
    return processes;
}

void clear_key_state()
{
    std::array<BYTE, key_count> keys{};
    THROW_IF_WIN32_BOOL_FALSE(SetKeyboardState(keys.data()));
}

void hold_key(std::size_t key)
{
    constexpr BYTE is_down = 0x80;
    std::array<BYTE, key_count> keys{};
    keys.at(key) = is_down;
    THROW_IF_WIN32_BOOL_FALSE(SetKeyboardState(keys.data()));
}

auto key_state() -> std::array<BYTE, key_count>
{
    std::array<BYTE, key_count> keys{};
    THROW_IF_WIN32_BOOL_FALSE(GetKeyboardState(keys.data()));
    return keys;
}

auto position(HWND table) -> std::pair<int, int>
{
    constexpr auto before_first = static_cast<WPARAM>(-1);
    return {static_cast<int>(SendMessageW(table, LVM_GETNEXTITEM, before_first, LVNI_SELECTED)),
            static_cast<int>(SendMessageW(table, LVM_GETNEXTITEM, before_first, LVNI_FOCUSED))};
}

void select(HWND table, int row)
{
    LVITEMW item{};
    item.state = LVIS_FOCUSED | LVIS_SELECTED;
    item.stateMask = LVIS_FOCUSED | LVIS_SELECTED;
    SendMessageW(table, LVM_SETITEMSTATE, static_cast<WPARAM>(row), std::bit_cast<LPARAM>(&item));
}

auto reds_in(HWND window, const RECT& area) -> std::pair<int, int>
{
    std::vector<POINT> points;
    for (const auto across : std::views::iota(area.left, area.right))
    {
        for (const auto down : std::views::iota(area.top, area.bottom))
        {
            points.push_back({.x = across, .y = down});
        }
    }
    const auto red_of = [](COLORREF color) { return int{GetRValue(color)}; };
    const auto [darkest, lightest] = std::ranges::minmax(pixels_of(window, points), {}, red_of);
    return {red_of(darkest), red_of(lightest)};
}

void expect_readable_filter_box(HWND window, bool is_dark)
{
    auto* const box = filter_box(window);
    constexpr LONG border = 3;
    // PrintWindow fails for the box alone.
    const auto whole = control_area(window);
    auto inside = control_area(box);
    OffsetRect(&inside, -whole.left, -whole.top);
    InflateRect(&inside, -border, -border);
    // The caret has the color of the text.
    constexpr LONG caret = 12;
    inside.left += caret;
    const auto background = int{GetRValue(is_dark ? RGB(0x20, 0x20, 0x20) : GetSysColor(COLOR_WINDOW))};
    const auto text = int{GetRValue(is_dark ? RGB(0xFF, 0xFF, 0xFF) : GetSysColor(COLOR_WINDOWTEXT))};
    const auto [darkest, lightest] = reds_in(window, inside);
    EXPECT_EQ(is_dark ? darkest : lightest, background);
    // At least 4.5:1.
    constexpr int light_enough = 0x87;
    constexpr int dark_enough = 0x76;
    EXPECT_TRUE(is_dark ? lightest >= light_enough : darkest <= dark_enough) << darkest << " to " << lightest;
    SetWindowTextW(box, L"HHHH");
    EXPECT_EQ(reds_in(window, inside), std::minmax({background, text}));
    SetWindowTextW(box, L"");
}

auto pids(HWND table) -> std::vector<std::wstring>
{
    std::vector<std::wstring> result;
    for (const auto& row : cells(table))
    {
        result.push_back(row.at(1));
    }
    return result;
}

auto sort_arrows(HWND table) -> std::vector<int>
{
    auto* const header = std::bit_cast<HWND>(SendMessageW(table, LVM_GETHEADER, 0, 0));
    std::vector<int> result;
    for (const int column : columns)
    {
        HDITEMW item{};
        item.mask = HDI_FORMAT;
        SendMessageW(header, HDM_GETITEMW, static_cast<WPARAM>(column), std::bit_cast<LPARAM>(&item));
        const auto format = static_cast<unsigned>(item.fmt);
        const int ascending = (format & unsigned{HDF_SORTUP}) != 0 ? 1 : 0;
        const int descending = (format & unsigned{HDF_SORTDOWN}) != 0 ? 1 : 0;
        result.push_back(ascending - descending);
    }
    return result;
}

void click_first_header(HWND table)
{
    auto* const header = std::bit_cast<HWND>(SendMessageW(table, LVM_GETHEADER, 0, 0));
    constexpr auto inside = MAKELPARAM(40, 8);
    SendMessageW(header, WM_LBUTTONDOWN, MK_LBUTTON, inside);
    SendMessageW(header, WM_LBUTTONUP, 0, inside);
}

auto is_order_held(HWND window) -> bool
{
    return control_text(child(window, STATUSCLASSNAMEW)).contains(L"Order held while you use the table");
}

auto shown_and_waiting(HWND window) -> std::pair<std::vector<std::wstring>, bool>
{
    return {pids(child(window, WC_LISTVIEWW)),
            control_text(child(window, STATUSCLASSNAMEW)).contains(L"New processes waiting: 1")};
}

auto type_in_box(stepped_window& target, std::initializer_list<int> characters) -> pids_and_position
{
    auto* const window = target.window.handle();
    for (const auto character : characters)
    {
        PostMessageW(filter_box(window), WM_CHAR, static_cast<WPARAM>(character), 0);
    }
    wait_until_shown(target);
    auto* const table = child(window, WC_LISTVIEWW);
    return {pids(table), position(table)};
}

void CALLBACK report_event(HWINEVENTHOOK /*hook*/, DWORD /*event*/, HWND window, LONG /*object*/, LONG /*child*/,
                           DWORD /*thread*/, DWORD /*time*/)
{
    PostMessageW(GetAncestor(window, GA_ROOT), heard_event_message, 0, 0);
}

auto use_own_desktop() -> own_desktop
{
    const auto keys = key_state();
    // Another test process on the same desktop would take the focus away.
    const auto name = std::format(L"ProcessScopeTests{}", GetCurrentProcessId());
    wil::unique_hdesk desktop{CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr)};
    THROW_IF_WIN32_BOOL_FALSE(SetThreadDesktop(desktop.get()));
    return {.keys = keys, .handle = std::move(desktop)};
}

void show_next(stepped_window& target)
{
    step(target.engine);
    wait_until_shown(target);
}

auto incomplete(std::initializer_list<process_row> rows) -> collected_snapshot
{
    auto snapshot = snapshot_of(rows);
    snapshot.cause = denied;
    return snapshot;
}

void choose_current_interval(HWND window)
{
    SendMessageW(window, WM_COMMAND, first_interval_command + 1, 0);
}

auto focus_of(HWND window) -> HWND
{
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    THROW_IF_WIN32_BOOL_FALSE(GetGUIThreadInfo(GetWindowThreadProcessId(window, nullptr), &info));
    return info.hwndFocus;
}

void press(stepped_window& target, WPARAM key, bool is_alt_down)
{
    auto* const focus = focus_of(target.window.handle());
    constexpr LPARAM alt_is_down = 0x2000'0000;
    PostMessageW(focus, is_alt_down ? WM_SYSKEYDOWN : WM_KEYDOWN, key, is_alt_down ? alt_is_down : 0);
    wait_until_shown(target);
    PostMessageW(focus, is_alt_down ? WM_SYSKEYUP : WM_KEYUP, key, is_alt_down ? alt_is_down : 0);
    // The key posts a character, whose command can post another message.
    wait_until_shown(target);
    wait_until_shown(target);
}

auto is_paused(HWND window) -> bool
{
    const bool has_paused_title = control_text(window) == L"Paused - ProcessScope";
    EXPECT_EQ(control_text(pause_button(window)), has_paused_title ? L"&Resume" : L"&Pause");
    EXPECT_EQ(control_text(child(window, STATUSCLASSNAMEW)).ends_with(L"Paused"), has_paused_title);
    return has_paused_title;
}

auto menu_in(HWND menu_window) -> HMENU
{
    return std::bit_cast<HMENU>(SendMessageW(menu_window, MN_GETHMENU, 0, 0));
}

auto menu_window(HWND window) -> HWND
{
    HWND found = nullptr;
    wil::for_each_thread_window(GetWindowThreadProcessId(window, nullptr), [&found](HWND candidate) {
        constexpr int size = 16;
        std::array<wchar_t, size> name{};
        GetClassNameW(candidate, name.data(), size);
        if (std::wstring_view{name.data()} == L"#32768" && menu_in(candidate) != nullptr)
        {
            found = candidate;
        }
    });
    return found;
}

auto menu_items(HMENU menu) -> std::vector<std::wstring>
{
    std::vector<std::wstring> items;
    for (const int index : std::views::iota(0, GetMenuItemCount(menu)))
    {
        std::wstring text(longest_text, L'\0');
        MENUITEMINFOW item{};
        item.cbSize = sizeof(item);
        item.fMask = MIIM_STRING | MIIM_STATE | MIIM_FTYPE;
        item.dwTypeData = text.data();
        item.cch = static_cast<UINT>(longest_text);
        THROW_IF_WIN32_BOOL_FALSE(GetMenuItemInfoW(menu, static_cast<UINT>(index), TRUE, &item));
        // The previous call has stored the length of the text.
        text.resize(item.cch, L'\0');
        const bool has_bullet = (item.fType & MFT_RADIOCHECK) != 0 && (item.fState & MFS_CHECKED) != 0;
        const bool is_disabled = (item.fState & MFS_DISABLED) != 0;
        items.push_back(std::format(L"{}{}{}", is_disabled ? L"- " : L"", has_bullet ? L"* " : L"", text));
    }
    return items;
}

void expect_first_observation(stepped_window& target)
{
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    EXPECT_EQ(cell(child(target.window.handle(), WC_LISTVIEWW), {0, 2}), L"N/A");
}

void expect_interval(stepped_window& target, std::chrono::milliseconds interval)
{
    const auto before = target.api.clock.now();
    // The engine waits at most a second at a time.
    const auto waits = std::chrono::ceil<std::chrono::seconds>(interval).count();
    for ([[maybe_unused]] const auto wait : std::views::iota(0, waits))
    {
        step(target.engine);
    }
    EXPECT_EQ(target.api.clock.now() - before, interval);
    wait_until_shown(target);
    EXPECT_EQ(cell(child(target.window.handle(), WC_LISTVIEWW), {0, 2}), L"0.0%");
}

void click(HWND button)
{
    SendMessageW(GetParent(button), WM_COMMAND, static_cast<WPARAM>(GetDlgCtrlID(button)),
                 std::bit_cast<LPARAM>(button));
}

void expect_open_menu(stepped_window& target, bool is_open)
{
    // The key can post a character or a message for the menu.
    wait_until_shown(target);
    wait_until_shown(target);
    EXPECT_EQ(menu_window(target.window.handle()) != nullptr, is_open);
}

void wait_until_stopped(stepped_window& target)
{
    const auto end = std::chrono::steady_clock::now() + deadline;
    while (control_text(target.window.handle()) != L"Stopped - ProcessScope")
    {
        ASSERT_LT(std::chrono::steady_clock::now(), end);
        wait_until_shown(target);
    }
}

void stop_by_error(stepped_window& target)
{
    target.engine.due.release(1);
    wait_until_stopped(target);
}

auto stopped_message() -> shown_message
{
    return {.title = L"Stopped - ProcessScope",
            .background = RGB(0xFD, 0xE7, 0xE9),
            .dark_background = RGB(0x44, 0x27, 0x26),
            .start =
                L"Monitoring has stopped because of an error. Resume to try again. The table shows processes from ",
            .end = L" Cause: invalid vector subscript"};
}

void expect_bar_colors(stepped_window& target, HWND window, const shown_message& expected)
{
    // Windows cannot print this control by itself.
    const auto whole = control_area(window);
    const auto place = control_area(message_bar(window));
    const POINT inside{.x = place.left - whole.left + 1, .y = place.top - whole.top + 1};
    set_colors(target, true);
    EXPECT_EQ(pixels_of(window, vector_of({inside})).front(), expected.dark_background);
    const POINT corner{.x = inside.x - 1, .y = inside.y - 1};
    set_mode(target, color_mode::contrast);
    EXPECT_EQ(pixels_of(window, vector_of({corner, inside})),
              vector_of({GetSysColor(COLOR_WINDOWTEXT), GetSysColor(COLOR_WINDOW)}));
    set_colors(target, false);
    EXPECT_EQ(pixels_of(window, vector_of({corner, inside})), vector_of({expected.background, expected.background}));
}

void expect_message(stepped_window& target, HWND window, const shown_message& expected)
{
    auto* const bar = message_bar(window);
    ASSERT_NE(bar, nullptr);
    const auto text = control_text(bar);
    EXPECT_EQ(text.substr(0, expected.start.size()), expected.start);
    EXPECT_TRUE(text.ends_with(expected.end));
    EXPECT_EQ(control_text(window), expected.title);
    expect_bar_colors(target, window, expected);
}

auto listen_to_notifications(HWND window, announcements& heard) -> wil::com_ptr<IUIAutomation5>
{
    auto automation = wil::CoCreateInstance<CUIAutomation8, IUIAutomation5>(CLSCTX_INPROC_SERVER);
    const auto listener = Microsoft::WRL::Make<notification_listener>(heard);
    THROW_IF_FAILED(
        automation->AddNotificationEventHandler(element_of(window).get(), TreeScope_Subtree, nullptr, listener.Get()));
    return automation;
}
