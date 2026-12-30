#include "collection.h"
#include "main_window.h"
#include "monitoring.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include "stepped_engine.h"
#include "system_theme.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>
#include <objbase.h>

#include <CommCtrl.h>
#include <UIAutomationClient.h>
#include <UIAutomationCore.h>
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <print>
#include <ranges>
#include <semaphore>
#include <stop_token>
#include <string>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wil/win32_helpers.h>
#include <wil/windowing.h>
#include <wtypesbase.h>

using namespace std::chrono_literals;

// The window itself uses the first number.
static constexpr UINT test_message = WM_APP + 1;
static constexpr UINT focus_event_message = WM_APP + 3;

static auto process(std::uint32_t pid, std::string name, std::int64_t used_ticks) -> process_row
{
    constexpr std::uint64_t mib = 1048576;
    return {.info = {.pid = pid, .executable = std::move(name)},
            .memory = process_memory{.working_set = mib, .private_bytes = 2 * mib},
            .creation_time = pid,
            .user_time = used_ticks,
            .kernel_time = 0};
}

static auto snapshot_of(std::initializer_list<process_row> rows) -> collected_snapshot
{
    return {.rows = vector_of(rows)};
}

// For tests that do not look at the table's content.
static auto quiet_api() -> monitoring_api
{
    return {.capture = [] { return snapshot_of({}); }};
}

// Runs the window on this thread, as the program does, while the action uses it from another one. Then closes it.
static void run_with(main_window& window, const auto& action)
{
    auto* const handle = window.handle();
    const std::jthread user{[handle, &action] {
        const auto close = wil::scope_exit([handle] { PostMessageW(handle, WM_CLOSE, 0, 0); });
        try
        {
            action(handle);
        }
        catch (const wil::ResultException& error)
        {
            ADD_FAILURE() << error.what();
        }
    }};
    window.run(SW_SHOWNOACTIVATE);
    EXPECT_EQ(window.handle(), nullptr);
}

// Where the window tests can work at all, for the logs of an unknown computer.
static void print_desktop(HWND window)
{
    USEROBJECTFLAGS flags{};
    THROW_IF_WIN32_BOOL_FALSE(
        GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &flags, sizeof(flags), nullptr));
    std::println("window station visible: {}, window visible: {}, dpi: {}, displays: {}",
                 (flags.dwFlags & WSF_VISIBLE) != 0, IsWindowVisible(window) != FALSE, GetDpiForWindow(window),
                 GetSystemMetrics(SM_CMONITORS));
}

static auto center_pixel(HWND window) -> COLORREF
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
    return GetPixel(memory.get(), width / 2, height / 2);
}

TEST(main_window, paints_when_shown_without_activation)
{
    std::counting_semaphore<> painted{0};
    main_window window{quiet_api(), [&painted](UINT message, WPARAM, LPARAM lparam) -> std::optional<LRESULT> {
                           // The list sends this only while it paints.
                           if (message == WM_NOTIFY && std::bit_cast<const NMHDR*>(lparam)->code == NM_CUSTOMDRAW)
                           {
                               painted.release(1);
                           }
                           return std::nullopt;
                       }};
    run_with(window, [&painted](HWND handle) {
        ASSERT_TRUE(painted.try_acquire_for(deadline));
        print_desktop(handle);
        const auto pixel = center_pixel(handle);
        std::println("Painted, client pixel: {:#08x}", pixel);
        EXPECT_EQ(pixel, GetSysColor(COLOR_WINDOW));
    });
}

// A point beside the activity line, at the same place in every size of the icon.
static auto tile_color(HICON icon) -> COLORREF
{
    ICONINFO parts{};
    THROW_IF_WIN32_BOOL_FALSE(GetIconInfo(icon, &parts));
    const wil::unique_hbitmap mask{parts.hbmMask};
    const wil::unique_hbitmap color{parts.hbmColor};
    const wil::unique_hdc memory{CreateCompatibleDC(nullptr)};
    const auto selected = wil::SelectObject(memory.get(), color.get());
    // The hot spot of an icon is its center.
    return GetPixel(memory.get(), static_cast<int>(parts.xHotspot * 3 / 2), static_cast<int>(parts.yHotspot / 2));
}

TEST(main_window, shows_the_icon_of_the_program)
{
    main_window window{quiet_api(), {}};
    run_with(window, [](HWND handle) {
        constexpr COLORREF tile_blue = 0xD06F1F;
        for (const auto size : {GCLP_HICON, GCLP_HICONSM})
        {
            auto* const icon = std::bit_cast<HICON>(GetClassLongPtrW(handle, size));
            ASSERT_NE(icon, nullptr);
            EXPECT_EQ(tile_color(icon), tile_blue);
        }
    });
}

TEST(main_window, has_a_name_and_role_for_screen_readers)
{
    main_window window{quiet_api(), {}};
    run_with(window, [](HWND handle) {
        const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
        const auto automation = wil::CoCreateInstance<CUIAutomation8, IUIAutomation>(CLSCTX_INPROC_SERVER);
        wil::com_ptr<IUIAutomationElement> element;
        THROW_IF_FAILED(automation->ElementFromHandle(handle, &element));
        wil::unique_bstr name;
        THROW_IF_FAILED(element->get_CurrentName(&name));
        CONTROLTYPEID role = 0;
        THROW_IF_FAILED(element->get_CurrentControlType(&role));
        std::println("UI Automation name: {}, control type: {}",
                     std::filesystem::path{std::wstring{name.get()}}.string(), role);
        EXPECT_STREQ(name.get(), L"ProcessScope");
        EXPECT_EQ(role, UIA_WindowControlTypeId);
    });
}

template <typename exception> static auto failure_text(const auto& action) -> std::wstring
{
    try
    {
        action();
    }
    catch (const exception&)
    {
        return describe_failure(std::current_exception());
    }
    return L"no failure";
}

TEST(main_window, closes_after_a_failure_and_reports_the_first_one)
{
    int handled = 0;
    const main_window* target = nullptr;
    main_window window{quiet_api(), [&handled, &target](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
                           if (message == test_message)
                           {
                               ++handled;
                               SendMessageW(target->handle(), test_message + 1, 0, 0);
                               THROW_WIN32(ERROR_INVALID_DATA);
                           }
                           if (message == test_message + 1)
                           {
                               THROW_WIN32(ERROR_ACCESS_DENIED);
                           }
                           return std::nullopt;
                       }};
    target = &window;
    PostMessageW(window.handle(), test_message, 0, 0);
    PostMessageW(window.handle(), test_message, 0, 0);
    EXPECT_EQ(failure_text<wil::ResultException>([&window] { window.run(SW_SHOWNOACTIVATE); }),
              L"ProcessScope has to close because of an error.\n\nError code: 0x80070005");
    EXPECT_EQ(window.handle(), nullptr);
    EXPECT_EQ(handled, 1);
}

TEST(main_window, reports_a_failure_to_start_without_a_pending_quit)
{
    EXPECT_EQ(failure_text<std::system_error>([] {
                  const main_window window{quiet_api(), [](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
                                               if (message == WM_CREATE)
                                               {
                                                   throw std::system_error{ERROR_NOT_ENOUGH_MEMORY,
                                                                           std::system_category()};
                                               }
                                               return std::nullopt;
                                           }};
              }),
              L"ProcessScope has to close because of an error.\n\nError code: 0x80070008");
    MSG quit{};
    EXPECT_EQ(PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE), FALSE);
}

static auto child(HWND window, const wchar_t* type) -> HWND
{
    return THROW_LAST_ERROR_IF_NULL(FindWindowExW(window, nullptr, type, nullptr));
}

static constexpr std::size_t longest_text = 200;

static auto text_of(HWND window) -> std::wstring
{
    std::wstring text(longest_text, L'\0');
    const int length = GetWindowTextW(window, text.data(), static_cast<int>(longest_text));
    text.resize(static_cast<std::size_t>(length), L'\0');
    return text;
}

static auto cell(HWND table, std::pair<int, int> row_and_column) -> std::wstring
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

static constexpr auto columns = std::views::iota(0, 5);

static auto cells(HWND table) -> std::vector<std::vector<std::wstring>>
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

static auto row_of(std::initializer_list<std::wstring> texts) -> std::vector<std::wstring>
{
    return vector_of(texts);
}

namespace
{
// Shows what a stepped engine delivers.
struct stepped_window
{
    stepped_engine engine;
    std::counting_semaphore<> handled{0};
    // Belongs to the window's thread.
    int focus_events = 0;
    main_window window{stepped_api(engine), [this](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
                           if (message == test_message)
                           {
                               handled.release(1);
                           }
                           focus_events += message == focus_event_message ? 1 : 0;
                           return std::nullopt;
                       }};
};
} // namespace

// The window handles its posted messages in order, so it has shown each earlier update when it handles this one.
static void wait_until_shown(stepped_window& target)
{
    PostMessageW(target.window.handle(), test_message, 0, 0);
    ASSERT_TRUE(is_signalled(target.handled));
}

static auto headings(HWND table) -> std::vector<std::pair<std::wstring, unsigned>>
{
    std::vector<std::pair<std::wstring, unsigned>> result;
    for (const int column : columns)
    {
        std::wstring text(longest_text, L'\0');
        LVCOLUMNW heading{};
        heading.mask = LVCF_FMT | LVCF_TEXT;
        heading.pszText = text.data();
        heading.cchTextMax = static_cast<int>(longest_text);
        SendMessageW(table, LVM_GETCOLUMNW, static_cast<WPARAM>(column), std::bit_cast<LPARAM>(&heading));
        // The list adds a flag of its own.
        result.emplace_back(text.c_str(), static_cast<unsigned>(heading.fmt) & unsigned{LVCFMT_JUSTIFYMASK});
    }
    return result;
}

TEST(main_window, aligns_names_and_pids_left_and_measurements_right)
{
    main_window window{quiet_api(), {}};
    run_with(window, [](HWND handle) {
        const auto expected = vector_of<std::pair<std::wstring, unsigned>>({{L"Name", LVCFMT_LEFT},
                                                                            {L"PID", LVCFMT_LEFT},
                                                                            {L"CPU", LVCFMT_RIGHT},
                                                                            {L"Working Set (MiB)", LVCFMT_RIGHT},
                                                                            {L"Private Bytes (MiB)", LVCFMT_RIGHT}});
        EXPECT_EQ(headings(child(handle, WC_LISTVIEWW)), expected);
    });
}

static auto area_of(HWND window) -> RECT
{
    RECT area{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(window, &area));
    return area;
}

static auto height_of(HWND window) -> LONG
{
    const auto area = area_of(window);
    return area.bottom - area.top;
}

static auto column_widths(HWND table) -> std::vector<LRESULT>
{
    std::vector<LRESULT> widths;
    for (const int column : columns)
    {
        widths.push_back(SendMessageW(table, LVM_GETCOLUMNWIDTH, static_cast<WPARAM>(column), 0));
    }
    return widths;
}

// Asks the window to draw a cell, as the list does, and leaves its font selected.
static void select_cell_font(HWND window, HDC canvas, int column)
{
    NMLVCUSTOMDRAW drawing{};
    drawing.nmcd.hdr = {.hwndFrom = child(window, WC_LISTVIEWW), .idFrom = 0, .code = NM_CUSTOMDRAW};
    drawing.nmcd.dwDrawStage = CDDS_SUBITEM | CDDS_ITEMPREPAINT;
    drawing.nmcd.hdc = canvas;
    drawing.iSubItem = column;
    EXPECT_EQ(SendMessageW(window, WM_NOTIFY, 0, std::bit_cast<LPARAM>(&drawing)), CDRF_NEWFONT);
}

static auto cell_fonts(HWND window) -> std::vector<std::pair<std::wstring, LONG>>
{
    const wil::unique_hdc canvas{CreateCompatibleDC(nullptr)};
    std::vector<std::pair<std::wstring, LONG>> fonts;
    for (const int column : columns)
    {
        select_cell_font(window, canvas.get(), column);
        LOGFONTW font{};
        GetObjectW(GetCurrentObject(canvas.get(), OBJ_FONT), sizeof(font), &font);
        // Windows stores the size of the characters as a negative height.
        fonts.emplace_back(&font.lfFaceName[0], -font.lfHeight);
    }
    return fonts;
}

using fonts_and_widths = std::pair<std::vector<std::pair<std::wstring, LONG>>, std::vector<LRESULT>>;

static auto cell_style(HWND window) -> fonts_and_widths
{
    return {cell_fonts(window), column_widths(child(window, WC_LISTVIEWW))};
}

static auto expected_style(LONG font_size, std::initializer_list<LRESULT> widths) -> fonts_and_widths
{
    std::vector<std::pair<std::wstring, LONG>> fonts;
    fonts.resize(columns.size(), {L"Cascadia Code", font_size});
    fonts.front().first = L"Segoe UI Variable Text";
    return {std::move(fonts), vector_of(widths)};
}

static void change_display_scale(HWND window, WORD dpi, RECT suggested)
{
    SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(dpi, dpi), std::bit_cast<LPARAM>(&suggested));
}

static constexpr WORD double_dpi = 192;
static constexpr WPARAM normal_text = 100;
static constexpr WPARAM largest_text = 225;
// Fits on the small display of a build server.
static constexpr RECT suggested_area{.left = 40, .top = 40, .right = 940, .bottom = 740};

static void expect_area(const RECT& actual, const RECT& expected)
{
    EXPECT_EQ(std::tie(actual.left, actual.top, actual.right, actual.bottom),
              std::tie(expected.left, expected.top, expected.right, expected.bottom));
}

static auto header_and_status_line_heights(HWND window) -> std::pair<LONG, LONG>
{
    return {height_of(child(child(window, WC_LISTVIEWW), WC_HEADERW)), height_of(child(window, STATUSCLASSNAMEW))};
}

TEST(main_window, follows_the_display_scale_and_area_from_the_message)
{
    main_window window{quiet_api(), {}};
    run_with(window, [](HWND handle) {
        // The user's own setting does not matter here.
        SendMessageW(handle, text_size_changed, normal_text, 0);
        change_display_scale(handle, USER_DEFAULT_SCREEN_DPI, suggested_area);
        EXPECT_EQ(cell_style(handle), expected_style(14, {400, 96, 80, 140, 140}));
        const auto [header, status_line] = header_and_status_line_heights(handle);
        change_display_scale(handle, double_dpi, suggested_area);
        EXPECT_EQ(cell_style(handle), expected_style(28, {800, 192, 160, 280, 280}));
        const auto [large_header, large_status_line] = header_and_status_line_heights(handle);
        EXPECT_GT(large_header, header * 3 / 2);
        EXPECT_GT(large_status_line, status_line * 3 / 2);
        expect_area(area_of(handle), suggested_area);
    });
}

TEST(main_window, follows_the_text_size)
{
    main_window window{quiet_api(), {}};
    run_with(window, [](HWND handle) {
        change_display_scale(handle, USER_DEFAULT_SCREEN_DPI, suggested_area);
        SendMessageW(handle, text_size_changed, largest_text, 0);
        EXPECT_EQ(cell_style(handle), expected_style(32, {900, 216, 180, 315, 315}));
        expect_area(area_of(handle), suggested_area);
        SendMessageW(handle, text_size_changed, normal_text, 0);
        EXPECT_EQ(cell_style(handle), expected_style(14, {400, 96, 80, 140, 140}));
    });
}

TEST(main_window, keeps_the_users_column_widths_in_proportion)
{
    main_window window{quiet_api(), {}};
    run_with(window, [](HWND handle) {
        constexpr LPARAM chosen = 200;
        auto* const table = child(handle, WC_LISTVIEWW);
        change_display_scale(handle, USER_DEFAULT_SCREEN_DPI, suggested_area);
        SendMessageW(table, LVM_SETCOLUMNWIDTH, 0, chosen);
        change_display_scale(handle, double_dpi, suggested_area);
        EXPECT_EQ(column_widths(table).front(), chosen * 2);
    });
}

static auto visible_row_count(HWND window) -> LRESULT
{
    return SendMessageW(child(window, WC_LISTVIEWW), LVM_GETCOUNTPERPAGE, 0, 0);
}

// At this width, the table has a horizontal scroll bar.
static void expect_three_rows_at_the_smallest_size(HWND window)
{
    constexpr UINT flags = SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE;
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window, nullptr, 0, 0, 1, 1, flags));
    const auto rows = visible_row_count(window);
    EXPECT_GE(rows, 3);
    EXPECT_LE(rows, 4);
}

TEST(main_window, always_has_room_for_three_rows)
{
    main_window window{quiet_api(), {}};
    run_with(window, [](HWND handle) {
        SendMessageW(handle, text_size_changed, normal_text, 0);
        expect_three_rows_at_the_smallest_size(handle);
        // The window grows by itself.
        SendMessageW(handle, text_size_changed, largest_text, 0);
        EXPECT_GE(visible_row_count(handle), 3);
        change_display_scale(handle, double_dpi, suggested_area);
        expect_three_rows_at_the_smallest_size(handle);
    });
}

TEST(main_window, opens_at_its_default_size_or_as_large_as_the_screen_allows)
{
    main_window window{quiet_api(), {}};
    run_with(window, [](HWND handle) {
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        THROW_IF_WIN32_BOOL_FALSE(GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor));
        const auto& screen = monitor.rcWork;
        const auto scaled = [dpi = static_cast<int>(GetDpiForWindow(handle))](int size) {
            return LONG{MulDiv(size, dpi, USER_DEFAULT_SCREEN_DPI)};
        };
        const auto area = area_of(handle);
        EXPECT_EQ(area.right - area.left, std::min(scaled(900), screen.right - screen.left));
        EXPECT_EQ(area.bottom - area.top, std::min(scaled(760), screen.bottom - screen.top));
        RECT visible{};
        IntersectRect(&visible, &area, &screen);
        expect_area(visible, area);
    });
}

TEST(main_window, fills_the_window_with_the_table_and_the_status_line)
{
    main_window window{quiet_api(), {}};
    run_with(window, [](HWND handle) {
        change_display_scale(handle, double_dpi, suggested_area);
        RECT client{};
        THROW_IF_WIN32_BOOL_FALSE(GetClientRect(handle, &client));
        POINT origin{};
        ClientToScreen(handle, &origin);
        OffsetRect(&client, origin.x, origin.y);
        const auto table = area_of(child(handle, WC_LISTVIEWW));
        const auto status_line = area_of(child(handle, STATUSCLASSNAMEW));
        RECT both{};
        UnionRect(&both, &table, &status_line);
        expect_area(both, client);
        EXPECT_EQ(table.bottom, status_line.top);
    });
}

TEST(main_window, fits_the_longest_expected_values_in_the_default_columns)
{
    main_window window{quiet_api(), {}};
    run_with(window, [](HWND handle) {
        const auto texts = vector_of<std::wstring>({L"Microsoft.Management.Services.IntuneWindowsAgent.exe",
                                                    L"4294967295", L"100.0%", L"9999999.9", L"9999999.9"});
        const auto widths = column_widths(child(handle, WC_LISTVIEWW));
        const wil::unique_hdc canvas{CreateCompatibleDC(nullptr)};
        for (const int column : columns)
        {
            const auto& text = texts.at(static_cast<std::size_t>(column));
            select_cell_font(handle, canvas.get(), column);
            SIZE size{};
            THROW_IF_WIN32_BOOL_FALSE(
                GetTextExtentPoint32W(canvas.get(), text.c_str(), static_cast<int>(text.size()), &size));
            // The list leaves 6 pixels at each side.
            EXPECT_LE(size.cx + 12, widths.at(static_cast<std::size_t>(column))) << column;
        }
    });
}

static void use_table_and_status_line(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    EXPECT_EQ(cells(table), vector_of({row_of({L"idle.exe", L"1", L"N/A", L"1.0", L"2.0"}),
                                       row_of({L"gone.exe", L"2", L"N/A", L"1.0", L"2.0"}),
                                       row_of({L"caf\u00e9.exe", L"3", L"N/A", L"1.0", L"2.0"})}));
    step(target.engine);
    wait_until_shown(target);
    EXPECT_EQ(cells(table), vector_of({row_of({L"caf\u00e9.exe", L"3", L"25.0%", L"1.0", L"2.0"}),
                                       row_of({L"idle.exe", L"1", L"0.0%", L"1.0", L"2.0"})}));
    EXPECT_TRUE(text_of(child(window, STATUSCLASSNAMEW)).starts_with(L"Processes: 2  \u2022  Updated: "));
}

TEST(main_window, shows_each_observation_in_the_table_and_the_status_line)
{
    // Of one processor in one second.
    constexpr std::int64_t quarter = 2'500'000;
    stepped_window target{
        .engine = {
            .results = vector_of<collection_result>(
                {snapshot_of({process(1, "idle.exe", 0), process(2, "gone.exe", 0), process(3, "caf\u00e9.exe", 0)}),
                 snapshot_of({process(1, "idle.exe", 0), process(3, "caf\u00e9.exe", quarter)})})}};
    run_with(target.window, [&target](HWND window) { use_table_and_status_line(target, window); });
}

static void CALLBACK report_focus_event(HWINEVENTHOOK /*hook*/, DWORD /*event*/, HWND window, LONG /*object*/,
                                        LONG /*child*/, DWORD /*thread*/, DWORD /*time*/)
{
    PostMessageW(GetAncestor(window, GA_ROOT), focus_event_message, 0, 0);
}

static void change_row_count(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    LVITEMW item{};
    item.state = LVIS_FOCUSED | LVIS_SELECTED;
    item.stateMask = LVIS_FOCUSED | LVIS_SELECTED;
    SendMessageW(table, LVM_SETITEMSTATE, 0, std::bit_cast<LPARAM>(&item));
    wait_until_shown(target);
    const int before = target.focus_events;
    EXPECT_GT(before, 0);
    step(target.engine);
    wait_until_shown(target);
    EXPECT_EQ(cells(table).size(), 4U);
    EXPECT_EQ(target.focus_events, before);
}

static void change_row_count_with_focus()
{
    // Its own desktop, so that taking the focus does not disturb the user.
    const wil::unique_hdesk desktop{CreateDesktopW(L"ProcessScopeTests", nullptr, nullptr, 0, GENERIC_ALL, nullptr)};
    THROW_IF_WIN32_BOOL_FALSE(SetThreadDesktop(desktop.get()));
    stepped_window target{.engine = {.results = vector_of<collection_result>(
                                         {snapshot_of({process(1, "a", 0), process(2, "b", 0), process(3, "c", 0)}),
                                          snapshot_of({process(1, "a", 0), process(2, "b", 0), process(3, "c", 0),
                                                       process(4, "d", 0)})})}};
    const wil::unique_hwineventhook hook{
        SetWinEventHook(EVENT_OBJECT_FOCUS, EVENT_OBJECT_FOCUS, wil::GetModuleInstanceHandle(), &report_focus_event,
                        GetCurrentProcessId(), GetCurrentThreadId(), WINEVENT_INCONTEXT)};
    ASSERT_TRUE(hook);
    // The window gives the focus to its table.
    SetFocus(target.window.handle());
    run_with(target.window, [&target, &desktop](HWND window) {
        THROW_IF_WIN32_BOOL_FALSE(SetThreadDesktop(desktop.get()));
        change_row_count(target, window);
    });
}

[[noreturn]] static void exit_after_changing_row_count()
{
    change_row_count_with_focus();
    std::quick_exit(testing::Test::HasFailure() ? EXIT_FAILURE : EXIT_SUCCESS);
}

TEST(main_window, raises_no_focus_event_when_processes_join_or_leave)
{
    // In its own process, because the window class loses its icon when another desktop closes.
    EXPECT_EXIT(exit_after_changing_row_count(), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

TEST(main_window, closes_after_an_engine_error)
{
    const auto capture = [] -> collection_result { THROW_WIN32(ERROR_ACCESS_DENIED); };
    main_window window{{.capture = capture}, {}};
    EXPECT_EQ(failure_text<wil::ResultException>([&window] { window.run(SW_SHOWNOACTIVATE); }),
              L"ProcessScope has to close because of an error.\n\nError code: 0x8007023e");
}

TEST(main_window, closes_with_a_wake_up_still_queued)
{
    stepped_engine engine{.results = vector_of<collection_result>({snapshot_of({})})};
    main_window window{stepped_api(engine), {}};
    ASSERT_TRUE(is_signalled(engine.idle));
    PostMessageW(window.handle(), text_size_changed, normal_text, 0);
    SendMessageW(window.handle(), WM_CLOSE, 0, 0);
    window.run(SW_SHOWNOACTIVATE);
    EXPECT_EQ(window.handle(), nullptr);
}

TEST(main_window, closes_while_observations_keep_arriving)
{
    std::counting_semaphore<> captured{0};
    std::chrono::steady_clock::time_point now;
    const auto capture = [&captured] {
        captured.release(1);
        return snapshot_of({process(1, "a", 0)});
    };
    const auto wait = [&now](const std::stop_token& /*stop*/, std::chrono::steady_clock::time_point time) {
        now = time;
    };
    main_window window{{.capture = capture, .clock = {.now = [&now] { return now; }, .wait = wait}}, {}};
    run_with(window, [&captured](HWND /*handle*/) {
        constexpr int enough = 1'000;
        for ([[maybe_unused]] const int count : std::views::iota(0, enough))
        {
            ASSERT_TRUE(is_signalled(captured));
        }
    });
}

TEST(main_window, waits_for_a_running_capture_after_closing)
{
    std::counting_semaphore<> started{0};
    std::counting_semaphore<> closing{0};
    std::atomic<bool> has_returned = false;
    const auto capture = [&started, &closing, &has_returned] {
        started.release(1);
        EXPECT_TRUE(is_signalled(closing));
        has_returned = true;
        return snapshot_of({});
    };
    main_window window{{.capture = capture}, [&closing](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
                           if (message == WM_CLOSE)
                           {
                               closing.release(1);
                           }
                           return std::nullopt;
                       }};
    run_with(window, [&started](HWND /*window*/) { ASSERT_TRUE(is_signalled(started)); });
    EXPECT_TRUE(has_returned);
}

// The message queue is full, so not even the worker's last message arrives.
static void run_with_full_queue()
{
    std::counting_semaphore<> never{0};
    const auto capture = [thread = GetCurrentThreadId()] -> collection_result {
        while (PostThreadMessageW(thread, WM_NULL, 0, 0) != FALSE)
        {
        }
        THROW_WIN32(ERROR_ACCESS_DENIED);
    };
    const main_window window{{.capture = capture}, {}};
    std::ignore = is_signalled(never);
}

TEST(main_window, ends_the_program_when_the_last_wake_up_cannot_be_posted)
{
    EXPECT_DEATH(run_with_full_queue(), "");
}

static auto visible_window(DWORD thread) -> HWND
{
    HWND found = nullptr;
    wil::for_each_thread_window(thread, [&found](HWND window) {
        if (IsWindowVisible(window) != FALSE)
        {
            found = window;
        }
    });
    return found;
}

// Polls because Windows does not announce the first window of another process. Null when the process ends or is late.
static auto wait_for_window(const PROCESS_INFORMATION& process) -> HWND
{
    constexpr DWORD poll_milliseconds = 10;
    constexpr int attempts = 1'000;
    for (int attempt = 0; attempt < attempts; ++attempt)
    {
        if (auto* const window = visible_window(process.dwThreadId))
        {
            return window;
        }
        if (WaitForSingleObject(process.hProcess, poll_milliseconds) != WAIT_TIMEOUT)
        {
            break;
        }
    }
    return nullptr;
}

TEST(gui_program, starts_with_per_monitor_scaling_and_closes_with_exit_code_zero)
{
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_SHOWNOACTIVATE;
    wil::unique_process_information process;
    THROW_IF_WIN32_BOOL_FALSE(
        CreateProcessW(GUI_PROGRAM, nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process));
    // Does nothing after a normal exit.
    const auto end = wil::scope_exit([&process] { TerminateProcess(process.hProcess, EXIT_FAILURE); });
    auto* const window = wait_for_window(process);
    ASSERT_NE(window, nullptr);
    EXPECT_TRUE(
        AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(window), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2));
    PostMessageW(window, WM_CLOSE, 0, 0);
    ASSERT_EQ(WaitForSingleObject(process.hProcess, static_cast<DWORD>(std::chrono::milliseconds{deadline}.count())),
              WAIT_OBJECT_0);
    DWORD exit_code = EXIT_FAILURE;
    THROW_IF_WIN32_BOOL_FALSE(GetExitCodeProcess(process.hProcess, &exit_code));
    EXPECT_EQ(exit_code, static_cast<DWORD>(EXIT_SUCCESS));
}
