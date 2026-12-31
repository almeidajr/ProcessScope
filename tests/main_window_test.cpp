#include "capture_failure.h"
#include "collection.h"
#include "main_window.h"
#include "monitoring.h"
#include "monitoring_view.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include "stepped_engine.h"
#include "system_theme.h"
#include "window_messages.h"
#include "window_style.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>
#include <combaseapi.h>
#include <objbase.h>

#include <CommCtrl.h>
#include <UIAutomationClient.h>
#include <UIAutomationCore.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <dwmapi.h>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <print>
#include <ranges>
#include <semaphore>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <strsafe.h>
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
#include <wrl/client.h>
#include <wrl/implements.h>
#include <wtypes.h>
#include <wtypesbase.h>

using namespace std::chrono_literals;

// The window itself uses WM_APP.
static constexpr UINT test_message = WM_APP + 1;
static constexpr UINT heard_event_message = WM_APP + 3;
static constexpr UINT hold_message = WM_APP + 4;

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

static auto quiet_api() -> monitoring_api
{
    return {.capture = [] { return snapshot_of({}); }};
}

static auto fixed_settings() -> settings_reader
{
    return {.read_appearance = [] { return windows_appearance{}; }, .is_screen_reader_flag_set = [] { return false; }};
}

// Real mouse input goes to whatever lies below, and Windows does not activate the window when another one closes. So
// only simulated input reaches the window.
static void ignore_real_input(HWND window)
{
    constexpr BYTE opaque = 255;
    SetWindowLongPtrW(window, GWL_EXSTYLE, WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    THROW_IF_WIN32_BOOL_FALSE(SetLayeredWindowAttributes(window, 0, opaque, LWA_ALPHA));
}

// Runs the window on this thread, as the program does, while the action uses it from another one. Then closes it.
static void run_with(main_window& window, const auto& action)
{
    auto* const handle = window.handle();
    ignore_real_input(handle);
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

// For the log of a build server, whose desktop decides whether the window tests can work.
static void print_desktop(HWND window)
{
    USEROBJECTFLAGS flags{};
    THROW_IF_WIN32_BOOL_FALSE(
        GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &flags, sizeof(flags), nullptr));
    std::println("window station visible: {}, window visible: {}, dpi: {}, displays: {}",
                 (flags.dwFlags & WSF_VISIBLE) != 0, IsWindowVisible(window) != FALSE, GetDpiForWindow(window),
                 GetSystemMetrics(SM_CMONITORS));
}

// The points are relative to the window.
static auto pixels_of(HWND window, const std::vector<POINT>& points) -> std::vector<COLORREF>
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

static auto center_pixel(HWND window) -> COLORREF
{
    RECT area{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(window, &area));
    return pixels_of(window, vector_of<POINT>({{.x = (area.right - area.left) / 2, .y = (area.bottom - area.top) / 2}}))
        .front();
}

TEST(main_window, paints_when_shown_without_activation)
{
    std::counting_semaphore<> painted{0};
    main_window window{quiet_api(),
                       [&painted](UINT message, WPARAM, LPARAM lparam) -> std::optional<LRESULT> {
                           // The list sends this only while it paints.
                           if (message == WM_NOTIFY && std::bit_cast<const NMHDR*>(lparam)->code == NM_CUSTOMDRAW)
                           {
                               painted.release(1);
                           }
                           return std::nullopt;
                       },
                       fixed_settings()};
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
    main_window window{quiet_api(), {}, fixed_settings()};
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

// Needs COM on the calling thread, which must not be the window's.
static auto element_of(HWND window) -> wil::com_ptr<IUIAutomationElement>
{
    const auto automation = wil::CoCreateInstance<CUIAutomation8, IUIAutomation>(CLSCTX_INPROC_SERVER);
    wil::com_ptr<IUIAutomationElement> element;
    THROW_IF_FAILED(automation->ElementFromHandle(window, &element));
    return element;
}

static auto accessible_name(HWND window) -> wil::unique_bstr
{
    wil::unique_bstr name;
    THROW_IF_FAILED(element_of(window)->get_CurrentName(&name));
    return name;
}

TEST(main_window, has_a_name_and_role_for_screen_readers)
{
    main_window window{quiet_api(), {}, fixed_settings()};
    run_with(window, [](HWND handle) {
        const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
        const auto element = element_of(handle);
        const auto name = accessible_name(handle);
        CONTROLTYPEID role = 0;
        THROW_IF_FAILED(element->get_CurrentControlType(&role));
        std::println("UI Automation name: {}, control type: {}",
                     std::filesystem::path{std::wstring{name.get()}}.string(), role);
        EXPECT_STREQ(name.get(), L"ProcessScope");
        EXPECT_EQ(role, UIA_WindowControlTypeId);
    });
}

template <typename exception> static auto failure_text(bool has_started, const auto& action) -> std::wstring
{
    try
    {
        action();
    }
    catch (const exception&)
    {
        return describe_failure(std::current_exception(), has_started);
    }
    return L"no failure";
}

// In the language of Windows.
static auto windows_error_text(int error) -> std::wstring
{
    return std::filesystem::path{std::system_category().message(error), std::filesystem::path::auto_format}.wstring();
}

TEST(main_window, closes_after_a_failure_and_reports_the_first_one)
{
    int handled = 0;
    const main_window* target = nullptr;
    main_window window{quiet_api(),
                       [&handled, &target](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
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
                       },
                       fixed_settings()};
    target = &window;
    PostMessageW(window.handle(), test_message, 0, 0);
    PostMessageW(window.handle(), test_message, 0, 0);
    EXPECT_EQ(failure_text<wil::ResultException>(true, [&window] { window.run(SW_SHOWNOACTIVATE); }),
              std::format(L"ProcessScope has to close because of an error.\n\nCause: {}\nError code: 0x80070005",
                          windows_error_text(ERROR_ACCESS_DENIED)));
    EXPECT_EQ(window.handle(), nullptr);
    EXPECT_EQ(handled, 1);
}

TEST(main_window, reports_a_failure_to_start_without_a_pending_quit)
{
    EXPECT_EQ(failure_text<std::system_error>(false,
                                              [] {
                                                  const main_window window{
                                                      quiet_api(),
                                                      [](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
                                                          if (message == WM_CREATE)
                                                          {
                                                              throw std::system_error{ERROR_NOT_ENOUGH_MEMORY,
                                                                                      std::system_category()};
                                                          }
                                                          return std::nullopt;
                                                      },
                                                      fixed_settings()};
                                              }),
              std::format(L"ProcessScope could not start.\n\nCause: {}\nError code: 0x80070008",
                          windows_error_text(ERROR_NOT_ENOUGH_MEMORY)));
    MSG quit{};
    EXPECT_EQ(PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE), FALSE);
}

TEST(main_window, describes_a_failure_with_the_accented_text_of_the_exception)
{
    EXPECT_EQ(
        failure_text<std::invalid_argument>(
            true, [] { throw std::invalid_argument{std::filesystem::path{std::wstring{L"A\u{e7}\u{e3}o"}}.string()}; }),
        L"ProcessScope has to close because of an error.\n\nCause: A\u{e7}\u{e3}o\nError code: 0x80070057");
}

static auto child(HWND window, const wchar_t* type) -> HWND
{
    return THROW_LAST_ERROR_IF_NULL(FindWindowExW(window, nullptr, type, nullptr));
}

static auto pause_button(HWND window) -> HWND
{
    return child(window, WC_BUTTONW);
}

static auto interval_button(HWND window) -> HWND
{
    return THROW_LAST_ERROR_IF_NULL(FindWindowExW(window, pause_button(window), WC_BUTTONW, nullptr));
}

static auto filter_box(HWND window) -> HWND
{
    return child(window, WC_EDITW);
}

static constexpr std::size_t longest_text = 300;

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

// Still answers messages that other threads send, as a busy window does now and then.
static auto is_signalled_while_answering(std::counting_semaphore<>& signal) -> bool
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

// Counts how often the table draws each of its first rows.
static void count_draw(std::array<int, 4>& draws, LPARAM lparam)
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

namespace
{
struct stepped_window
{
    stepped_engine engine;
    monitoring_api api = stepped_api(engine);
    std::counting_semaphore<> handled{0};
    // The window's thread waits for this one after it has received hold_message.
    std::counting_semaphore<> released{0};
    std::atomic<windows_appearance> appearance = windows_appearance{};
    std::atomic<bool> is_screen_reader_flag_set = false;
    // Those that the test listens to. Belongs to the window's thread.
    int heard_events = 0;
    int failed_copies = 0;
    std::array<int, 4> draws{};
    main_window window{api,
                       [this](UINT message, WPARAM, LPARAM lparam) -> std::optional<LRESULT> {
                           if (message == test_message)
                           {
                               handled.release(1);
                           }
                           if (message == hold_message)
                           {
                               EXPECT_TRUE(is_signalled_while_answering(released));
                           }
                           heard_events += message == heard_event_message ? 1 : 0;
                           failed_copies += message == copy_failed ? 1 : 0;
                           if (message == WM_NOTIFY)
                           {
                               count_draw(draws, lparam);
                           }
                           return std::nullopt;
                       },
                       {.read_appearance = [this] { return static_cast<windows_appearance>(appearance); },
                        .is_screen_reader_flag_set = [this] { return bool{is_screen_reader_flag_set}; }}};
};
} // namespace

static void change_appearance(stepped_window& target, const windows_appearance& changed)
{
    target.appearance = changed;
    SendMessageW(target.window.handle(), settings_changed, 0, 0);
}

static void set_text_size(stepped_window& target, unsigned percent)
{
    windows_appearance changed = target.appearance;
    changed.text_percent = percent;
    change_appearance(target, changed);
}

// Simulates a computer with the dark theme.
static void set_mode(stepped_window& target, color_mode mode)
{
    const windows_appearance current = target.appearance;
    change_appearance(target, {.text_percent = current.text_percent, .mode = mode, .has_dark_theme = true});
}

static void set_colors(stepped_window& target, bool is_dark)
{
    set_mode(target, is_dark ? color_mode::dark : color_mode::light);
}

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
    main_window window{quiet_api(), {}, fixed_settings()};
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

static constexpr WORD medium_dpi = 144;
static constexpr WORD double_dpi = 192;
static constexpr unsigned normal_text = 100;
static constexpr unsigned large_text = 150;
static constexpr unsigned largest_text = 225;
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
    // The user's own setting does not matter here.
    main_window window{quiet_api(), {}, fixed_settings()};
    run_with(window, [](HWND handle) {
        change_display_scale(handle, USER_DEFAULT_SCREEN_DPI, suggested_area);
        EXPECT_EQ(cell_style(handle), expected_style(14, {400, 96, 80, 140, 140}));
        const auto [header, status_line] = header_and_status_line_heights(handle);
        change_display_scale(handle, double_dpi, suggested_area);
        EXPECT_EQ(cell_style(handle), expected_style(28, {800, 192, 160, 280, 280}));
        const auto [large_header, large_status_line] = header_and_status_line_heights(handle);
        EXPECT_GT(large_header, header * 3 / 2);
        EXPECT_GT(large_status_line, status_line * 3 / 2);
        // At a larger scale, the smallest window is wider than this area.
        change_display_scale(handle, medium_dpi, suggested_area);
        expect_area(area_of(handle), suggested_area);
    });
}

TEST(main_window, follows_the_text_size)
{
    stepped_window target{.engine = {.results = vector_of<collection_result>({snapshot_of({})})}};
    run_with(target.window, [&target](HWND handle) {
        change_display_scale(handle, USER_DEFAULT_SCREEN_DPI, suggested_area);
        set_text_size(target, large_text);
        expect_area(area_of(handle), suggested_area);
        set_text_size(target, largest_text);
        EXPECT_EQ(cell_style(handle), expected_style(32, {900, 216, 180, 315, 315}));
        // The command bar no longer fits.
        EXPECT_GT(area_of(handle).right, suggested_area.right);
        set_text_size(target, normal_text);
        EXPECT_EQ(cell_style(handle), expected_style(14, {400, 96, 80, 140, 140}));
    });
}

static auto placed_controls(HWND window) -> std::vector<HWND>
{
    return vector_of({pause_button(window), interval_button(window), filter_box(window), child(window, WC_LISTVIEWW),
                      child(window, STATUSCLASSNAMEW)});
}

static auto areas_of_controls(HWND window) -> std::vector<std::array<LONG, 4>>
{
    std::vector<std::array<LONG, 4>> areas;
    for (auto* const control : placed_controls(window))
    {
        const auto area = area_of(control);
        areas.push_back({area.left, area.top, area.right, area.bottom});
    }
    return areas;
}

static void shrink_controls(HWND window, UINT flags)
{
    for (auto* const control : placed_controls(window))
    {
        constexpr int side = 10;
        THROW_IF_WIN32_BOOL_FALSE(
            SetWindowPos(control, nullptr, 0, 0, side, side, flags | SWP_NOZORDER | SWP_NOACTIVATE));
    }
}

// Windows does this after a text size change.
TEST(main_window, keeps_its_layout_when_windows_restores_the_previous_sizes)
{
    std::counting_semaphore<> has_moved{0};
    main_window window{quiet_api(),
                       [&has_moved](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
                           if (message == test_message)
                           {
                               has_moved.release(1);
                           }
                           return std::nullopt;
                       },
                       fixed_settings()};
    run_with(window, [&has_moved](HWND handle) {
        const auto expected = areas_of_controls(handle);
        shrink_controls(handle, SWP_ASYNCWINDOWPOS);
        // Arrives after the moves, which wait in the same queue.
        PostMessageW(handle, test_message, 0, 0);
        ASSERT_TRUE(is_signalled(has_moved));
        EXPECT_EQ(areas_of_controls(handle), expected);
    });
}

TEST(main_window, lays_out_again_after_a_new_frame)
{
    main_window window{quiet_api(), {}, fixed_settings()};
    run_with(window, [](HWND handle) {
        const auto expected = areas_of_controls(handle);
        shrink_controls(handle, 0);
        EXPECT_NE(areas_of_controls(handle), expected);
        constexpr UINT only_frame = SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE;
        THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(handle, nullptr, 0, 0, 0, 0, only_frame));
        EXPECT_EQ(areas_of_controls(handle), expected);
    });
}

TEST(main_window, keeps_the_users_column_widths_in_proportion)
{
    main_window window{quiet_api(), {}, fixed_settings()};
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

static void expect_inside_window(HWND control)
{
    const auto place = area_of(control);
    const auto window = area_of(GetParent(control));
    EXPECT_GT(place.left, window.left);
    EXPECT_LT(place.right, window.right);
}

static void expect_to_fit(HWND button)
{
    SIZE text{};
    // Asks for the width too.
    text.cx = 0;
    EXPECT_EQ(SendMessageW(button, BCM_GETIDEALSIZE, 0, std::bit_cast<LPARAM>(&text)), TRUE);
    const auto place = area_of(button);
    EXPECT_LE(text.cx, place.right - place.left);
    EXPECT_LE(text.cy, place.bottom - place.top);
    expect_inside_window(button);
}

static void expect_filter_box_to_fit(HWND window)
{
    auto* const box = filter_box(window);
    const auto canvas = wil::GetDC(box);
    const auto selected = wil::SelectObject(canvas.get(), std::bit_cast<HFONT>(SendMessageW(box, WM_GETFONT, 0, 0)));
    constexpr std::wstring_view hint = L"Filter by name or PID (Ctrl+F)";
    SIZE text{};
    THROW_IF_WIN32_BOOL_FALSE(GetTextExtentPoint32W(canvas.get(), hint.data(), static_cast<int>(hint.size()), &text));
    RECT place{};
    THROW_IF_WIN32_BOOL_FALSE(GetClientRect(box, &place));
    const auto height = place.bottom;
    // Without the margins.
    SendMessageW(box, EM_GETRECT, 0, std::bit_cast<LPARAM>(&place));
    EXPECT_LE(text.cx, place.right - place.left);
    EXPECT_LE(place.top + text.cy, height);
    expect_inside_window(box);
}

static void expect_both_buttons_to_fit(HWND window)
{
    for (const auto index : std::views::iota(0U, interval_choices.size()))
    {
        SendMessageW(window, WM_COMMAND, first_interval_command + index, 0);
        expect_to_fit(pause_button(window));
        expect_to_fit(interval_button(window));
    }
}

// Null while the message bar is hidden.
static auto message_bar(HWND window) -> HWND
{
    // The first static control names the table.
    auto* const label = child(window, WC_STATICW);
    auto* const bar = THROW_LAST_ERROR_IF_NULL(FindWindowExW(window, label, WC_STATICW, nullptr));
    return IsWindowVisible(bar) != FALSE ? bar : nullptr;
}

static auto failed() -> collection_result
{
    // STATUS_INFO_LENGTH_MISMATCH.
    constexpr std::int32_t status = -1'073'741'820;
    return std::unexpected(
        collection_failure{.native = native_failure{.operation = native_operation::retry_exhaustion, .status = status},
                           .fallback = no_snapshot});
}

static void run_after(std::initializer_list<collection_result> results, const auto& action)
{
    stepped_window target{.engine = {.results = vector_of(results)}};
    run_with(target.window, [&target, &action](HWND window) {
        ASSERT_TRUE(is_signalled(target.engine.idle));
        wait_until_shown(target);
        for ([[maybe_unused]] const auto& next : target.engine.results | std::views::drop(1))
        {
            step(target.engine);
            wait_until_shown(target);
        }
        action(target, window);
    });
}

static void resize(HWND window, SIZE size)
{
    constexpr UINT flags = SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE;
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window, nullptr, 0, 0, size.cx, size.cy, flags));
}

static constexpr SIZE smallest{.cx = 1, .cy = 1};

TEST(main_window, always_has_room_for_the_command_bar)
{
    run_after({snapshot_of({})}, [](stepped_window& target, HWND handle) {
        for (const auto dpi : {WORD{USER_DEFAULT_SCREEN_DPI}, medium_dpi, double_dpi})
        {
            for (const auto text_size : {normal_text, largest_text})
            {
                set_text_size(target, text_size);
                change_display_scale(handle, dpi, suggested_area);
                resize(handle, smallest);
                expect_both_buttons_to_fit(handle);
                expect_filter_box_to_fit(handle);
            }
        }
    });
}

// At this width, the table has a horizontal scroll bar.
static void expect_three_rows_at_the_smallest_size(HWND window)
{
    resize(window, smallest);
    const auto rows = visible_row_count(window);
    EXPECT_GE(rows, 3);
    EXPECT_LE(rows, 4);
}

TEST(main_window, always_has_room_for_three_rows_and_a_message)
{
    run_after({failed(), snapshot_of({})}, [](stepped_window& target, HWND handle) {
        EXPECT_EQ(text_of(message_bar(handle)), L"Monitoring has recovered.");
        expect_three_rows_at_the_smallest_size(handle);
        // The window grows by itself.
        set_text_size(target, largest_text);
        EXPECT_GE(visible_row_count(handle), 3);
        change_display_scale(handle, double_dpi, suggested_area);
        expect_three_rows_at_the_smallest_size(handle);
    });
}

static void expect_bar_in_place(HWND window, LONG height)
{
    const auto bar = area_of(message_bar(window));
    const auto table = area_of(child(window, WC_LISTVIEWW));
    const auto status_line = area_of(child(window, STATUSCLASSNAMEW));
    expect_area(bar, {.left = table.left, .top = table.bottom, .right = table.right, .bottom = status_line.top});
    EXPECT_EQ(bar.bottom - bar.top, height);
}

// At 100%.
static constexpr LONG one_line_bar_height = 44;

static auto row_area(HWND table, int row) -> RECT
{
    RECT area{};
    area.left = LVIR_BOUNDS;
    SendMessageW(table, LVM_GETITEMRECT, static_cast<WPARAM>(row), std::bit_cast<LPARAM>(&area));
    return area;
}

static void grow_message_bar(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    change_display_scale(window, USER_DEFAULT_SCREEN_DPI, suggested_area);
    wait_until_shown(target);
    SendMessageW(table, WM_VSCROLL, SB_BOTTOM, 0);
    const auto top_row = static_cast<int>(SendMessageW(table, LVM_GETTOPINDEX, 0, 0));
    EXPECT_GT(top_row, 0);
    const auto place = row_area(table, top_row);
    step(target.engine);
    wait_until_shown(target);
    expect_bar_in_place(window, one_line_bar_height);
    EXPECT_EQ(SendMessageW(table, LVM_GETTOPINDEX, 0, 0), top_row);
    expect_area(row_area(table, top_row), place);
    constexpr SIZE narrow{.cx = 600, .cy = 600};
    constexpr LONG two_line_bar_height = 62;
    resize(window, narrow);
    expect_bar_in_place(window, two_line_bar_height);
}

static auto many_processes() -> collected_snapshot
{
    constexpr std::uint32_t last = 100;
    collected_snapshot processes;
    for (const auto pid : std::views::iota(1U, last))
    {
        processes.rows.push_back(process(pid, "a", 0));
    }
    return processes;
}

TEST(main_window, grows_the_message_bar_upwards_without_moving_a_row)
{
    const auto processes = many_processes();
    auto without_memory = processes;
    without_memory.cause = denied;
    stepped_window target{.engine = {.results = vector_of<collection_result>({processes, without_memory})}};
    run_with(target.window, [&target](HWND window) { grow_message_bar(target, window); });
}

static auto work_area(HWND window) -> RECT
{
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    THROW_IF_WIN32_BOOL_FALSE(GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor));
    return monitor.rcWork;
}

TEST(main_window, opens_at_its_default_size_or_as_large_as_the_screen_allows)
{
    main_window window{quiet_api(), {}, fixed_settings()};
    run_with(window, [](HWND handle) {
        const auto screen = work_area(handle);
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

// Stands for a position that Windows can choose.
static void move_to_corner(HWND window)
{
    constexpr int side = 200;
    const auto screen = work_area(window);
    THROW_IF_WIN32_BOOL_FALSE(SetWindowPos(window, nullptr, screen.right - side, screen.bottom - side, side, side,
                                           SWP_NOZORDER | SWP_NOACTIVATE));
}

TEST(main_window, opens_on_the_screen_when_large_text_makes_it_wider)
{
    bool is_moving = false;
    main_window window{quiet_api(),
                       [&window, &is_moving](UINT message, WPARAM, LPARAM) {
                           if (message == WM_CREATE)
                           {
                               is_moving = true;
                               move_to_corner(window.handle());
                               is_moving = false;
                           }
                           // The controls that the window would lay out do not exist yet.
                           return is_moving && message == WM_SIZE ? std::optional<LRESULT>{0} : std::nullopt;
                       },
                       {.read_appearance = [] { return windows_appearance{.text_percent = largest_text}; },
                        .is_screen_reader_flag_set = [] { return false; }}};
    run_with(window, [](HWND handle) {
        const auto screen = work_area(handle);
        const auto area = area_of(handle);
        EXPECT_EQ(area.left, std::max(screen.left, screen.right - (area.right - area.left)));
        EXPECT_EQ(area.top, std::max(screen.top, screen.bottom - (area.bottom - area.top)));
    });
}

// With normal text at 200%.
static void expect_command_bar_in_place(HWND window)
{
    POINT origin{};
    ClientToScreen(window, &origin);
    constexpr RECT pause_place{.left = 8, .top = 8, .right = 200, .bottom = 72};
    constexpr RECT interval_place{.left = 216, .top = 8, .right = 576, .bottom = 72};
    constexpr RECT box_place{.left = 592, .top = 18, .right = 992, .bottom = 62};
    for (const auto& [control, place] :
         {std::pair{pause_button(window), pause_place}, std::pair{interval_button(window), interval_place},
          std::pair{filter_box(window), box_place}})
    {
        auto area = area_of(control);
        OffsetRect(&area, -origin.x, -origin.y);
        expect_area(area, place);
    }
}

TEST(main_window, puts_each_control_in_its_place)
{
    main_window window{quiet_api(), {}, fixed_settings()};
    run_with(window, [](HWND handle) {
        change_display_scale(handle, double_dpi, suggested_area);
        expect_command_bar_in_place(handle);
        RECT client{};
        THROW_IF_WIN32_BOOL_FALSE(GetClientRect(handle, &client));
        POINT origin{};
        ClientToScreen(handle, &origin);
        OffsetRect(&client, origin.x, origin.y);
        const auto table = area_of(child(handle, WC_LISTVIEWW));
        const auto status_line = area_of(child(handle, STATUSCLASSNAMEW));
        // The command bar is 40 pixels high at 100%.
        constexpr LONG command_bar_height = 80;
        client.top += command_bar_height;
        RECT both{};
        UnionRect(&both, &table, &status_line);
        expect_area(both, client);
        EXPECT_EQ(table.bottom, status_line.top);
    });
}

TEST(main_window, fits_the_longest_expected_values_in_the_default_columns)
{
    main_window window{quiet_api(), {}, fixed_settings()};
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
    EXPECT_EQ(cells(table), vector_of({row_of({L"caf\u{e9}.exe", L"3", L"N/A", L"1.0", L"2.0"}),
                                       row_of({L"gone.exe", L"2", L"N/A", L"1.0", L"2.0"}),
                                       row_of({L"idle.exe", L"1", L"N/A", L"1.0", L"2.0"})}));
    step(target.engine);
    wait_until_shown(target);
    EXPECT_EQ(cells(table), vector_of({row_of({L"caf\u{e9}.exe", L"3", L"25.0%", L"1.0", L"2.0"}),
                                       row_of({L"idle.exe", L"1", L"0.0%", L"1.0", L"2.0"}),
                                       row_of({L"gone.exe (ended)", L"2", L"", L"", L""})}));
    EXPECT_TRUE(text_of(child(window, STATUSCLASSNAMEW)).starts_with(L"Processes: 2  \u{2022}  Updated: "));
}

TEST(main_window, shows_each_observation_in_the_table_and_the_status_line)
{
    // In 100 ns ticks: a quarter of one processor for a second.
    constexpr std::int64_t quarter = 2'500'000;
    stepped_window target{
        .engine = {
            .results = vector_of<collection_result>(
                {snapshot_of({process(1, "idle.exe", 0), process(2, "gone.exe", 0), process(3, "caf\u{e9}.exe", 0)}),
                 snapshot_of({process(1, "idle.exe", 0), process(3, "caf\u{e9}.exe", quarter)})})}};
    run_with(target.window, [&target](HWND window) { use_table_and_status_line(target, window); });
}

static void draw_changed_row(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    step(target.engine);
    wait_until_shown(target);
    UpdateWindow(table);
    EXPECT_EQ(cell(table, {1, 2}), L"0.0%");
    wait_until_shown(target);
    target.draws = {};
    step(target.engine);
    wait_until_shown(target);
    UpdateWindow(table);
    wait_until_shown(target);
    EXPECT_EQ(cell(table, {1, 2}), L"25.0%");
    // The list also draws the row below a changed one.
    EXPECT_GT(target.draws.at(1), 0);
    EXPECT_EQ(target.draws.front(), 0);
    EXPECT_EQ(target.draws.back(), 0);
}

TEST(main_window, draws_only_the_rows_that_an_observation_changes)
{
    // In 100 ns ticks: a quarter of one processor for a second.
    constexpr std::int64_t quarter = 2'500'000;
    stepped_window target{
        .engine = {
            .results = vector_of<collection_result>(
                {snapshot_of({process(1, "a", 0), process(2, "b", 0), process(3, "c", 0), process(4, "d", 0)}),
                 snapshot_of({process(1, "a", 0), process(2, "b", quarter), process(3, "c", 0), process(4, "d", 0)}),
                 snapshot_of({process(1, "a", quarter), process(2, "b", 2 * quarter), process(3, "c", 0),
                              process(4, "d", 0)})})}};
    run_with(target.window, [&target](HWND window) { draw_changed_row(target, window); });
}

static constexpr std::size_t key_count = 256;

// The list and the shortcuts read Ctrl and Shift from here.
static void clear_key_state()
{
    std::array<BYTE, key_count> keys{};
    THROW_IF_WIN32_BOOL_FALSE(SetKeyboardState(keys.data()));
}

static void hold_key(std::size_t key)
{
    constexpr BYTE is_down = 0x80;
    std::array<BYTE, key_count> keys{};
    keys.at(key) = is_down;
    THROW_IF_WIN32_BOOL_FALSE(SetKeyboardState(keys.data()));
}

static auto key_state() -> std::array<BYTE, key_count>
{
    std::array<BYTE, key_count> keys{};
    THROW_IF_WIN32_BOOL_FALSE(GetKeyboardState(keys.data()));
    return keys;
}

// The selected and the focused row, or -1.
static auto position(HWND table) -> std::pair<int, int>
{
    constexpr auto before_first = static_cast<WPARAM>(-1);
    return {static_cast<int>(SendMessageW(table, LVM_GETNEXTITEM, before_first, LVNI_SELECTED)),
            static_cast<int>(SendMessageW(table, LVM_GETNEXTITEM, before_first, LVNI_FOCUSED))};
}

static void select(HWND table, int row)
{
    LVITEMW item{};
    item.state = LVIS_FOCUSED | LVIS_SELECTED;
    item.stateMask = LVIS_FOCUSED | LVIS_SELECTED;
    SendMessageW(table, LVM_SETITEMSTATE, static_cast<WPARAM>(row), std::bit_cast<LPARAM>(&item));
}

// Selects a row, and returns the selected and the focused row after the next observation.
static auto position_after_move(int row) -> std::pair<int, int>
{
    constexpr std::int64_t ticks = 2'500'000;
    std::pair<int, int> result;
    stepped_window target{
        .engine = {.results = vector_of<collection_result>(
                       {snapshot_of({process(1, "calm", 0), process(2, "gone", 0), process(3, "work", 0)}),
                        snapshot_of({process(1, "calm", 0), process(3, "work", ticks)})})}};
    run_with(target.window, [&target, &result, row](HWND window) {
        auto* const table = child(window, WC_LISTVIEWW);
        ASSERT_TRUE(is_signalled(target.engine.idle));
        wait_until_shown(target);
        select(table, row);
        step(target.engine);
        wait_until_shown(target);
        EXPECT_EQ(cell(table, {0, 0}), L"work");
        EXPECT_EQ(cell(table, {1, 0}), L"calm");
        result = position(table);
    });
    return result;
}

TEST(main_window, keeps_the_selection_and_focus_on_their_process)
{
    EXPECT_EQ(position_after_move(0), (std::pair{1, 1}));
    EXPECT_EQ(position_after_move(2), (std::pair{0, 0}));
    // The selected process has ended.
    EXPECT_EQ(position_after_move(1), (std::pair{2, 2}));
}

static void wait_until_row_leaves(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    select(table, 2);
    // The process ends at the first step, and its row stays for three seconds.
    for (const std::size_t rows : {3U, 3U, 3U, 2U})
    {
        step(target.engine);
        PostMessageW(table, WM_KEYDOWN, VK_F5, 0);
        wait_until_shown(target);
        EXPECT_EQ(cells(table).size(), rows);
    }
    // The arrow keys continue from the last row.
    EXPECT_EQ(position(table), (std::pair{-1, 1}));
}

TEST(main_window, clears_the_selection_when_an_ended_row_leaves)
{
    constexpr std::size_t observations = 5;
    clear_key_state();
    std::vector<collection_result> results;
    results.assign(observations, snapshot_of({process(1, "a", 0), process(2, "b", 0)}));
    results.front() = snapshot_of({process(1, "a", 0), process(2, "b", 0), process(3, "c", 0)});
    stepped_window target{.engine = {.results = std::move(results)}};
    run_with(target.window, [&target](HWND window) { wait_until_row_leaves(target, window); });
}

// A pixel right of the name.
static auto background_of(HWND table, int row) -> COLORREF
{
    constexpr LONG margin = 8;
    const auto area = row_area(table, row);
    const auto name_width = static_cast<LONG>(SendMessageW(table, LVM_GETCOLUMNWIDTH, 0, 0));
    return pixels_of(table,
                     vector_of<POINT>({{.x = area.left + name_width - margin, .y = (area.top + area.bottom) / 2}}))
        .front();
}

// The red parts of the darkest and the lightest pixel. Smoothing brings the edges of text closer to the background.
static auto reds_in(HWND window, const RECT& area) -> std::pair<int, int>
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

static constexpr LONG text_width = 60;

static auto reds_of_name(HWND table, int row) -> std::pair<int, int>
{
    constexpr LONG border = 3;
    auto area = row_area(table, row);
    area.right = area.left + text_width;
    InflateRect(&area, -border, -border);
    return reds_in(table, area);
}

static auto selected_background(HWND table, int row) -> COLORREF
{
    select(table, row);
    return background_of(table, row);
}

// Of an unmarked row, an ended one and a new one.
static void expect_row_backgrounds(HWND table, std::initializer_list<COLORREF> expected)
{
    const auto backgrounds = {background_of(table, 0), background_of(table, 1), background_of(table, 2)};
    EXPECT_EQ(vector_of(backgrounds), vector_of(expected));
}

static void expect_same_selection_on_each_row(HWND table)
{
    const auto selection = selected_background(table, 0);
    const auto marked_selections = {selected_background(table, 2), selected_background(table, 1)};
    EXPECT_EQ(vector_of(marked_selections), vector_of({selection, selection}));
}

static constexpr int dark_grey = 0x5F;
static constexpr int light_grey = 0xB8;

static void expect_dark_rows(HWND table)
{
    expect_row_backgrounds(table, {RGB(0x20, 0x20, 0x20), RGB(0x4C, 0x26, 0x29), RGB(0x1E, 0x42, 0x26)});
    EXPECT_GT(reds_of_name(table, 0).second, light_grey);
    EXPECT_LE(reds_of_name(table, 1).second, light_grey);
}

static void compare_row_colors(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    set_colors(target, true);
    expect_dark_rows(table);
    set_colors(target, false);
    expect_same_selection_on_each_row(table);
    EXPECT_GE(reds_of_name(table, 1).first, dark_grey);
    set_colors(target, true);
    EXPECT_LE(reds_of_name(table, 1).second, light_grey);
}

TEST(main_window, colors_new_and_ended_rows_unless_they_are_selected)
{
    run_after(
        {snapshot_of({process(1, "a", 0), process(2, "b", 0)}), snapshot_of({process(1, "a", 0), process(3, "c", 0)})},
        compare_row_colors);
}

// The row under the pointer has a color of its own in the themes of Windows.
static void hover(HWND table, int row)
{
    SendMessageW(table, LVM_SETHOTITEM, static_cast<WPARAM>(row), 0);
}

static void expect_contrast_rows(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    const auto background = GetSysColor(COLOR_WINDOW);
    // The dark colors must not stay.
    set_colors(target, true);
    set_mode(target, color_mode::contrast);
    for (const int row : {0, 1, 2})
    {
        select(table, row);
        hover(table, row);
        expect_row_backgrounds(table, {background, background, background});
        EXPECT_LT(reds_of_name(table, row).first, dark_grey);
    }
}

TEST(main_window, uses_the_system_colors_for_every_row_with_a_contrast_theme)
{
    run_after(
        {snapshot_of({process(1, "a", 0), process(2, "b", 0)}), snapshot_of({process(1, "a", 0), process(3, "c", 0)})},
        expect_contrast_rows);
}

static auto ends_of(HWND table, int row) -> std::vector<COLORREF>
{
    const auto area = row_area(table, row);
    const auto middle = (area.top + area.bottom) / 2;
    return pixels_of(table, vector_of<POINT>({{.x = area.left, .y = middle}, {.x = area.right - 1, .y = middle}}));
}

static void expect_outline(stepped_window& target, HWND window, bool is_expected)
{
    auto* const table = child(window, WC_LISTVIEWW);
    select(table, 1);
    for (const auto& [is_dark, color] :
         {std::pair{false, RGB(0x76, 0x76, 0x76)}, std::pair{true, RGB(0x9A, 0x9A, 0x9A)}})
    {
        set_colors(target, is_dark);
        EXPECT_EQ(ends_of(table, 1) == vector_of({color, color}), is_expected);
        EXPECT_NE(ends_of(table, 0), vector_of({color, color}));
    }
    set_mode(target, color_mode::contrast);
    const auto text = GetSysColor(COLOR_WINDOWTEXT);
    EXPECT_EQ(ends_of(table, 1) == vector_of({text, text}), is_expected);
}

TEST(main_window, outlines_the_selected_row_without_the_focus)
{
    run_after({snapshot_of({process(1, "a", 0), process(2, "b", 0)})},
              [](stepped_window& target, HWND window) { expect_outline(target, window, true); });
}

static auto is_dark_pixel(COLORREF color) -> bool
{
    constexpr int middle = 128;
    return std::max({GetRValue(color), GetGValue(color), GetBValue(color)}) < middle;
}

static void expect_title_bar(HWND window, bool is_dark)
{
    BOOL has_dark_title = FALSE;
    THROW_IF_FAILED(
        DwmGetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &has_dark_title, sizeof(has_dark_title)));
    EXPECT_EQ(has_dark_title != FALSE, is_dark);
}

// The parts of the window that have no color of their own.
static void expect_darkness(HWND window, bool is_dark)
{
    expect_title_bar(window, is_dark);
    const auto whole = area_of(window);
    auto* const table = child(window, WC_LISTVIEWW);
    const auto button = area_of(pause_button(window));
    const auto list = area_of(table);
    const auto header = area_of(child(table, WC_HEADERW));
    const auto status_line = area_of(child(window, STATUSCLASSNAMEW));
    const auto box = area_of(filter_box(window));
    constexpr LONG inside = 4;
    const std::array places{std::pair{"command bar", POINT{.x = list.right - inside, .y = button.top}},
                            std::pair{"corner of a button", POINT{.x = button.left, .y = button.top}},
                            std::pair{"button", POINT{.x = button.left + inside, .y = button.top + inside}},
                            std::pair{"filter box", POINT{.x = box.left + inside, .y = box.top + inside}},
                            std::pair{"box border", POINT{.x = box.left, .y = (box.top + box.bottom) / 2}},
                            std::pair{"header", POINT{.x = header.left + inside, .y = header.top + inside}},
                            std::pair{"scroll bar", POINT{.x = list.right - 2, .y = (list.top + list.bottom) / 2}},
                            std::pair{"status line", POINT{.x = status_line.left + 2, .y = status_line.bottom - 2}}};
    std::vector<POINT> points;
    std::ranges::transform(places, std::back_inserter(points),
                           [&whole](const auto& place) {
                               return POINT{.x = place.second.x - whole.left, .y = place.second.y - whole.top};
                           },
                           {});
    for (const auto& [place, color] : std::views::zip(places, pixels_of(window, points)) | std::views::as_const)
    {
        EXPECT_EQ(is_dark_pixel(color), is_dark) << place.first;
    }
}

static void expect_readable_heading(HWND window, bool is_dark)
{
    auto* const header = child(child(window, WC_LISTVIEWW), WC_HEADERW);
    const auto [darkest, lightest] =
        reds_in(header, {.left = 0, .top = 0, .right = text_width, .bottom = height_of(header)});
    constexpr int nearly_white = 0xE0;
    constexpr int nearly_black = 0x40;
    EXPECT_TRUE(is_dark ? lightest > nearly_white : darkest < nearly_black);
}

// The theme of Windows colors the hint, and the window colors the text.
static void expect_readable_filter_box(HWND window, bool is_dark)
{
    auto* const box = filter_box(window);
    constexpr LONG border = 3;
    // PrintWindow fails for the box alone.
    const auto whole = area_of(window);
    auto inside = area_of(box);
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

TEST(main_window, follows_the_light_and_dark_setting)
{
    if (!read_appearance().has_dark_theme)
    {
        GTEST_SKIP() << "This Windows has no dark theme.";
    }
    run_after({many_processes()}, [](stepped_window& target, HWND window) {
        for (const bool is_dark : {true, false, true})
        {
            set_colors(target, is_dark);
            expect_darkness(window, is_dark);
            expect_readable_heading(window, is_dark);
            expect_readable_filter_box(window, is_dark);
        }
    });
}

TEST(main_window, stays_light_without_the_dark_theme)
{
    run_after({many_processes()}, [](stepped_window& target, HWND window) {
        change_appearance(target, {.mode = color_mode::dark, .has_dark_theme = false});
        expect_darkness(window, false);
        EXPECT_EQ(background_of(child(window, WC_LISTVIEWW), 0), GetSysColor(COLOR_WINDOW));
        expect_readable_heading(window, false);
        expect_readable_filter_box(window, false);
    });
}

TEST(main_window, turns_everything_light_with_a_contrast_theme)
{
    run_after({many_processes()}, [](stepped_window& target, HWND window) {
        set_colors(target, true);
        set_mode(target, color_mode::contrast);
        expect_darkness(window, false);
        expect_readable_heading(window, false);
        expect_readable_filter_box(window, false);
    });
}

static void expect_system_colors(HWND table)
{
    const auto background = LRESULT{GetSysColor(COLOR_WINDOW)};
    EXPECT_EQ(SendMessageW(table, LVM_GETBKCOLOR, 0, 0), background);
    EXPECT_EQ(SendMessageW(table, LVM_GETTEXTBKCOLOR, 0, 0), background);
    EXPECT_EQ(SendMessageW(table, LVM_GETTEXTCOLOR, 0, 0), LRESULT{GetSysColor(COLOR_WINDOWTEXT)});
}

// Changing the system colors would affect the whole computer. So the table gets the colors of the previous theme by
// hand.
TEST(main_window, applies_the_colors_again_when_another_contrast_theme_replaces_the_first)
{
    run_after({many_processes()}, [](stepped_window& target, HWND window) {
        auto* const table = child(window, WC_LISTVIEWW);
        const auto font = SendMessageW(table, WM_GETFONT, 0, 0);
        set_mode(target, color_mode::contrast);
        constexpr auto previous = RGB(0x12, 0x34, 0x56);
        for (const UINT message : {LVM_SETBKCOLOR, LVM_SETTEXTBKCOLOR, LVM_SETTEXTCOLOR})
        {
            SendMessageW(table, message, 0, LPARAM{previous});
        }
        SendMessageW(window, settings_changed, 0, 0);
        expect_system_colors(table);
        // The sizes stay, because the text size is the same.
        EXPECT_EQ(SendMessageW(table, WM_GETFONT, 0, 0), font);
    });
}

static void leave_contrast_theme(stepped_window& target, HWND window)
{
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    auto* const table = child(window, WC_LISTVIEWW);
    step(target.engine);
    wait_until_shown(target);
    const auto light_colors = {background_of(table, 0), background_of(table, 1)};
    // Windows sends one of these last, but does not say which one.
    for (const auto& [message, detail] : {std::pair{WM_SYSCOLORCHANGE, 0}, std::pair{WM_THEMECHANGED, 0},
                                          std::pair{WM_SETTINGCHANGE, SPI_SETHIGHCONTRAST}})
    {
        set_mode(target, color_mode::contrast);
        target.appearance = windows_appearance{};
        SendMessageW(window, message, static_cast<WPARAM>(detail), 0);
        wait_until_shown(target);
        const auto colors = {background_of(table, 0), background_of(table, 1)};
        EXPECT_EQ(vector_of(colors), vector_of(light_colors)) << message;
    }
}

TEST(main_window, returns_to_the_colors_of_windows_after_a_contrast_theme)
{
    stepped_window target{
        .engine = {.results = vector_of<collection_result>(
                       {snapshot_of({process(1, "a", 0)}), snapshot_of({process(1, "a", 0), process(2, "b", 0)})})}};
    run_with(target.window, [&target](HWND window) { leave_contrast_theme(target, window); });
}

TEST(main_window, opens_although_the_system_colors_change_before_its_controls_exist)
{
    main_window window{quiet_api(),
                       [&window](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
                           // The handler gets it before the window creates its controls.
                           if (message == WM_CREATE)
                           {
                               SendMessageW(window.handle(), WM_SYSCOLORCHANGE, 0, 0);
                           }
                           return std::nullopt;
                       },
                       fixed_settings()};
    run_with(window, [](HWND handle) { EXPECT_NE(child(handle, WC_LISTVIEWW), nullptr); });
}

TEST(main_window, opens_with_the_colors_of_windows)
{
    main_window window{quiet_api(), {}, settings_reader{}};
    run_with(window, [](HWND handle) {
        DWORD is_light = TRUE;
        DWORD size = sizeof(is_light);
        // Keeps the default if the user has never chosen.
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &is_light, &size);
        expect_title_bar(handle, is_light == 0 && read_appearance().has_dark_theme);
    });
}

static void type_name(HWND table)
{
    for (const auto character : {L'N', L'1', L'5', L'0'})
    {
        SendMessageW(table, WM_CHAR, static_cast<WPARAM>(character), 0);
    }
    EXPECT_EQ(position(table), (std::pair{50, 50}));
    SendMessageW(table, WM_KEYDOWN, VK_DOWN, 0);
    EXPECT_EQ(position(table), (std::pair{51, 51}));
}

static void type_and_update(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    type_name(table);
    const auto top = SendMessageW(table, LVM_GETTOPINDEX, 0, 0);
    EXPECT_GT(top, 0);
    // One process joins, and the values of the others change.
    step(target.engine);
    // Typing holds the rows.
    PostMessageW(table, WM_KEYDOWN, VK_F5, 0);
    wait_until_shown(target);
    EXPECT_EQ(SendMessageW(table, LVM_GETITEMCOUNT, 0, 0), 101);
    EXPECT_EQ(cell(table, {51, 2}), L"0.0%");
    EXPECT_EQ(position(table), (std::pair{51, 51}));
    EXPECT_EQ(SendMessageW(table, LVM_GETTOPINDEX, 0, 0), top);
}

TEST(main_window, finds_a_typed_name_and_keeps_the_scroll_position)
{
    constexpr std::uint32_t first = 100;
    constexpr std::uint32_t last = 200;
    collected_snapshot before;
    for (const auto pid : std::views::iota(first, last))
    {
        before.rows.push_back(process(pid, std::format("n{}", pid), 0));
    }
    auto after = before;
    after.rows.push_back(process(last, "n200", 0));
    stepped_window target{.engine = {.results = vector_of<collection_result>({before, after})}};
    clear_key_state();
    run_with(target.window, [&target](HWND window) { type_and_update(target, window); });
}

static auto pids(HWND table) -> std::vector<std::wstring>
{
    std::vector<std::wstring> result;
    for (const auto& row : cells(table))
    {
        result.push_back(row.at(1));
    }
    return result;
}

// The arrow of each column: 1 for ascending, -1 for descending and 0 for none.
static auto sort_arrows(HWND table) -> std::vector<int>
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

// The name of the table for screen readers, the arrows and the order of the rows.
static auto sorting_of(HWND table) -> std::tuple<std::wstring, std::vector<int>, std::vector<std::wstring>>
{
    const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
    return {accessible_name(table).get(), sort_arrows(table), pids(table)};
}

static void click_first_header(HWND table)
{
    auto* const header = std::bit_cast<HWND>(SendMessageW(table, LVM_GETHEADER, 0, 0));
    constexpr auto inside = MAKELPARAM(40, 8);
    SendMessageW(header, WM_LBUTTONDOWN, MK_LBUTTON, inside);
    SendMessageW(header, WM_LBUTTONUP, 0, inside);
}

static auto is_order_held(HWND window) -> bool
{
    return text_of(child(window, STATUSCLASSNAMEW)).contains(L"Order held while you use the table");
}

static void sort_by_header(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    EXPECT_EQ(sorting_of(table), (std::tuple{L"Processes, sorted by CPU, descending", vector_of({0, 0, -1, 0, 0}),
                                             vector_of<std::wstring>({L"2", L"3", L"1"})}));
    select(table, 0);
    click_first_header(table);
    EXPECT_TRUE(is_order_held(window));
    EXPECT_EQ(sorting_of(table), (std::tuple{L"Processes, sorted by Name, ascending", vector_of({1, 0, 0, 0, 0}),
                                             vector_of<std::wstring>({L"2", L"3", L"1"})}));
    click_first_header(table);
    EXPECT_EQ(position(table), (std::pair{2, 2}));
    EXPECT_EQ(sorting_of(table), (std::tuple{L"Processes, sorted by Name, descending", vector_of({-1, 0, 0, 0, 0}),
                                             vector_of<std::wstring>({L"1", L"3", L"2"})}));
}

TEST(main_window, sorts_by_a_clicked_header_and_names_the_table_after_it)
{
    stepped_window target{.engine = {.results = vector_of<collection_result>(
                                         {snapshot_of({process(1, "c", 0), process(2, "a", 0), process(3, "b", 0)})})}};
    run_with(target.window, [&target](HWND window) { sort_by_header(target, window); });
}

// The PIDs, and whether the status line counts one more process.
static auto shown_and_waiting(HWND window) -> std::pair<std::vector<std::wstring>, bool>
{
    return {pids(child(window, WC_LISTVIEWW)),
            text_of(child(window, STATUSCLASSNAMEW)).contains(L"New processes waiting: 1")};
}

using pids_and_position = std::pair<std::vector<std::wstring>, std::pair<int, int>>;

static auto type_in_box(stepped_window& target, std::initializer_list<int> characters) -> pids_and_position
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

static void filter_while_typing(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    select(table, 1);
    EXPECT_EQ(type_in_box(target, {'C'}), (pids_and_position{row_of({L"1", L"2"}), {1, 1}}));
    EXPECT_EQ(type_in_box(target, {'H'}), (pids_and_position{row_of({L"1"}), {-1, 0}}));
    EXPECT_TRUE(text_of(child(window, STATUSCLASSNAMEW)).starts_with(L"Processes: 1 of 3  "));
    EXPECT_FALSE(is_order_held(window));
    EXPECT_EQ(type_in_box(target, {'\b', '\b'}), (pids_and_position{row_of({L"1", L"2", L"3"}), {-1, 0}}));
    EXPECT_EQ(type_in_box(target, {L'\u{e9}', '&', '&'}), (pids_and_position{row_of({L"3"}), {-1, 0}}));
}

static void filter_while_typing_and_ask_for_name(stepped_window& target, HWND window)
{
    filter_while_typing(target, window);
    const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
    EXPECT_STREQ(accessible_name(child(window, WC_LISTVIEWW)).get(),
                 L"Processes filtered by \"\u{e9}&&\", sorted by CPU, descending");
}

TEST(main_window, filters_the_table_with_each_typed_character_and_names_it_after_the_filter)
{
    clear_key_state();
    run_after({snapshot_of({process(1, "chrome.exe", 0), process(2, "cmd.exe", 0), process(3, "\u{e9}&&.exe", 0)})},
              filter_while_typing_and_ask_for_name);
}

TEST(main_window, updates_the_row_order_with_f5_in_the_filter_box)
{
    clear_key_state();
    run_after({snapshot_of({process(1, "a", 0)}), snapshot_of({process(1, "a", 0)}),
               snapshot_of({process(1, "a", 0), process(2, "ab", 0)})},
              [](stepped_window& target, HWND window) {
                  EXPECT_EQ(pids(child(window, WC_LISTVIEWW)), row_of({L"1"}));
                  PostMessageW(filter_box(window), WM_KEYDOWN, VK_F5, 0);
                  wait_until_shown(target);
                  EXPECT_EQ(pids(child(window, WC_LISTVIEWW)), row_of({L"1", L"2"}));
              });
}

TEST(main_window, describes_the_filter_box_with_a_hint_and_a_name)
{
    main_window window{quiet_api(), {}, fixed_settings()};
    run_with(window, [](HWND handle) {
        const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
        auto* const box = filter_box(handle);
        std::wstring hint(longest_text, L'\0');
        SendMessageW(box, EM_GETCUEBANNER, std::bit_cast<WPARAM>(hint.data()), static_cast<LPARAM>(longest_text));
        EXPECT_STREQ(hint.c_str(), L"Filter by name or PID (Ctrl+F)");
        EXPECT_STREQ(accessible_name(box).get(), L"Filter by name or PID");
        CONTROLTYPEID role = 0;
        THROW_IF_FAILED(element_of(box)->get_CurrentControlType(&role));
        EXPECT_EQ(role, UIA_EditControlTypeId);
    });
}

static void hold_and_update_order(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    // Windows repeats this message for a pointer at rest.
    constexpr auto pointer = MAKELPARAM(5, 50);
    SendMessageW(table, WM_MOUSEMOVE, 0, pointer);
    SendMessageW(table, WM_MOUSEMOVE, 0, pointer);
    EXPECT_FALSE(is_order_held(window));
    SendMessageW(table, WM_MOUSEMOVE, 0, pointer + 1);
    EXPECT_TRUE(is_order_held(window));
    step(target.engine);
    wait_until_shown(target);
    EXPECT_EQ(shown_and_waiting(window), (std::pair{vector_of<std::wstring>({L"1", L"2"}), true}));
    PostMessageW(table, WM_KEYDOWN, VK_F5, 0);
    wait_until_shown(target);
    EXPECT_EQ(shown_and_waiting(window), (std::pair{vector_of<std::wstring>({L"2", L"1", L"3"}), false}));
    EXPECT_EQ(target.engine.captures, 2U);
}

TEST(main_window, holds_the_rows_while_the_table_is_in_use_until_f5)
{
    // In 100 ns ticks: a quarter of one processor for a second.
    constexpr std::int64_t quarter = 2'500'000;
    clear_key_state();
    stepped_window target{
        .engine = {.results = vector_of<collection_result>(
                       {snapshot_of({process(1, "a", 0), process(2, "b", 0)}),
                        snapshot_of({process(1, "a", 0), process(2, "b", quarter), process(3, "c", 0)})})}};
    run_with(target.window, [&target](HWND window) { hold_and_update_order(target, window); });
}

TEST(main_window, counts_keys_and_scrolling_as_use_of_the_table)
{
    clear_key_state();
    const auto inputs = {std::pair{WM_KEYDOWN, WPARAM{VK_DOWN}}, std::pair{WM_MOUSEWHEEL, WPARAM{0}},
                         std::pair{WM_VSCROLL, WPARAM{SB_LINEDOWN}}};
    for (const auto& [message, value] : inputs)
    {
        stepped_window target{.engine = {.results = vector_of<collection_result>({snapshot_of({})})}};
        run_with(target.window, [&target, message, value](HWND window) {
            ASSERT_TRUE(is_signalled(target.engine.idle));
            wait_until_shown(target);
            EXPECT_FALSE(is_order_held(window));
            SendMessageW(child(window, WC_LISTVIEWW), message, value, 0);
            EXPECT_TRUE(is_order_held(window));
        });
    }
}

static void CALLBACK report_event(HWINEVENTHOOK /*hook*/, DWORD /*event*/, HWND window, LONG /*object*/, LONG /*child*/,
                                  DWORD /*thread*/, DWORD /*time*/)
{
    PostMessageW(GetAncestor(window, GA_ROOT), heard_event_message, 0, 0);
}

static void change_row_count(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    select(table, 0);
    wait_until_shown(target);
    const int before = target.heard_events;
    EXPECT_GT(before, 0);
    step(target.engine);
    wait_until_shown(target);
    EXPECT_EQ(cells(table).size(), 4U);
    // A late event would arrive before this returns.
    wait_until_shown(target);
    EXPECT_EQ(target.heard_events, before);
}

namespace
{
struct own_desktop
{
    std::array<BYTE, key_count> keys;
    wil::unique_hdesk handle;
};
} // namespace

// Makes a desktop of its own the thread's, so that taking the focus does not disturb the user.
static auto use_own_desktop() -> own_desktop
{
    const auto keys = key_state();
    // Another test process on the same desktop would take the focus away.
    const auto name = std::format(L"ProcessScopeTests{}", GetCurrentProcessId());
    wil::unique_hdesk desktop{CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr)};
    THROW_IF_WIN32_BOOL_FALSE(SetThreadDesktop(desktop.get()));
    return {.keys = keys, .handle = std::move(desktop)};
}

static void run_on_own_desktop(stepped_window& target, const own_desktop& desktop, const auto& action)
{
    // The window gives the focus to its table.
    SetFocus(target.window.handle());
    // A key or mouse button that the user presses while the thread changes desktops would stay down.
    auto keys = desktop.keys;
    THROW_IF_WIN32_BOOL_FALSE(SetKeyboardState(keys.data()));
    run_with(target.window, [&target, &desktop, &action](HWND window) {
        THROW_IF_WIN32_BOOL_FALSE(SetThreadDesktop(desktop.handle.get()));
        action(target, window);
    });
}

// Also counts the events from the first to the last kind.
static void run_with_events(std::pair<DWORD, DWORD> kinds, std::vector<collection_result> results, const auto& action)
{
    const auto desktop = use_own_desktop();
    stepped_window target{.engine = {.results = std::move(results)}};
    const wil::unique_hwineventhook hook{SetWinEventHook(kinds.first, kinds.second, wil::GetModuleInstanceHandle(),
                                                         &report_event, GetCurrentProcessId(), GetCurrentThreadId(),
                                                         WINEVENT_INCONTEXT)};
    ASSERT_TRUE(hook);
    run_on_own_desktop(target, desktop, action);
}

static void run_with_focus(std::vector<collection_result> results, const auto& action)
{
    run_with_events({EVENT_OBJECT_FOCUS, EVENT_OBJECT_SELECTIONWITHIN}, std::move(results), action);
}

static void change_row_count_with_focus()
{
    clear_key_state();
    run_with_focus(vector_of<collection_result>(
                       {snapshot_of({process(1, "a", 0), process(2, "b", 0), process(3, "c", 0)}),
                        snapshot_of({process(1, "a", 0), process(2, "b", 0), process(3, "c", 0), process(4, "d", 0)})}),
                   change_row_count);
}

static void start_with_stuck_button()
{
    hold_key(VK_SHIFT);
    const auto desktop = use_own_desktop();
    hold_key(VK_RBUTTON);
    stepped_window target{.engine = {.results = vector_of<collection_result>({snapshot_of({})})}};
    run_on_own_desktop(target, desktop, [](stepped_window& shown, HWND /*window*/) { wait_until_shown(shown); });
    EXPECT_LT(GetKeyState(VK_SHIFT), 0);
    EXPECT_EQ(key_state(), desktop.keys);
}

[[noreturn]] static void exit_after(const auto& test)
{
    test();
    // GoogleTest reports only what this process writes here.
    const auto& result = *testing::UnitTest::GetInstance()->current_test_info()->result();
    for (const int index : std::views::iota(0, result.total_part_count()))
    {
        const auto& failure = result.GetTestPartResult(index);
        std::println(stderr, "Line {}: {}", failure.line_number(), failure.message());
    }
    std::quick_exit(testing::Test::HasFailure() ? EXIT_FAILURE : EXIT_SUCCESS);
}

TEST(main_window, starts_on_its_own_desktop_with_only_the_requested_keys_down)
{
    EXPECT_EXIT(exit_after(start_with_stuck_button), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

TEST(main_window, raises_no_focus_event_when_processes_join_or_leave)
{
    // In its own process, because the window class loses its icon when another desktop closes.
    EXPECT_EXIT(exit_after(change_row_count_with_focus), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static void show_next(stepped_window& target)
{
    step(target.engine);
    wait_until_shown(target);
}

// At the default interval.
static void show_seconds(stepped_window& target, int count)
{
    for ([[maybe_unused]] const int second : std::views::iota(0, count))
    {
        show_next(target);
    }
}

static void sort_and_select_first(stepped_window& target, HWND table)
{
    ASSERT_TRUE(is_signalled(target.engine.idle));
    show_next(target);
    EXPECT_EQ(pids(table), vector_of<std::wstring>({L"2", L"1", L"3"}));
    select(table, 0);
    wait_until_shown(target);
    EXPECT_GT(target.heard_events, 0);
}

static void update_under_screen_reader(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    target.is_screen_reader_flag_set = true;
    sort_and_select_first(target, table);
    const int before = target.heard_events;
    // Without a screen reader, the rows would move at the last of these updates, five seconds after the first move.
    constexpr int move_interval = 5;
    show_seconds(target, move_interval);
    EXPECT_EQ((std::pair{cell(table, {1, 2}), cell(table, {2, 0})}), (std::pair{L"50.0%", L"c (ended)"}));
    EXPECT_EQ(shown_and_waiting(window), (std::pair{vector_of<std::wstring>({L"2", L"1", L"3"}), true}));
    // Now only the process list reveals a screen reader.
    target.is_screen_reader_flag_set = false;
    show_next(target);
    EXPECT_EQ(pids(table), vector_of<std::wstring>({L"2", L"1", L"3"}));
    // An event arrives after the update that raised it.
    wait_until_shown(target);
    EXPECT_EQ(target.heard_events, before);
    show_next(target);
    EXPECT_EQ(pids(table), vector_of<std::wstring>({L"1", L"2", L"4", L"3"}));
    wait_until_shown(target);
    EXPECT_GT(target.heard_events, before);
}

static void update_under_screen_reader_with_focus()
{
    clear_key_state();
    // In 100 ns ticks: half of one processor for a second.
    constexpr std::int64_t half = 5'000'000;
    constexpr std::uint32_t narrator = 5;
    const collection_result unchanged = snapshot_of({process(1, "a", 0), process(2, "b", half), process(3, "c", 0)});
    run_with_focus(
        vector_of<collection_result>(
            {snapshot_of({process(1, "a", 0), process(2, "b", 0), process(3, "c", 0)}), unchanged, unchanged, unchanged,
             unchanged, unchanged, snapshot_of({process(1, "a", half), process(2, "b", half), process(4, "d", 0)}),
             snapshot_of({process(1, "a", 2 * half), process(2, "b", half), process(4, "d", 0),
                          process(narrator, "Narrator.exe", 0)}),
             snapshot_of({process(1, "a", 3 * half), process(2, "b", half), process(4, "d", 0)})}),
        update_under_screen_reader);
}

TEST(main_window, raises_no_focus_or_selection_event_by_itself_while_a_screen_reader_runs)
{
    EXPECT_EXIT(exit_after(update_under_screen_reader_with_focus), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static auto incomplete(std::initializer_list<process_row> rows) -> collected_snapshot
{
    auto snapshot = snapshot_of(rows);
    snapshot.cause = denied;
    return snapshot;
}

static void choose_current_interval(HWND window)
{
    SendMessageW(window, WM_COMMAND, first_interval_command + 1, 0);
}

static auto count_events(stepped_window& target) -> int
{
    wait_until_shown(target);
    // The list raises an event for a new row when it first draws it.
    UpdateWindow(child(target.window.handle(), WC_LISTVIEWW));
    wait_until_shown(target);
    return target.heard_events;
}

static void expect_no_event(stepped_window& target, const auto& action)
{
    const int before = count_events(target);
    action();
    EXPECT_EQ(count_events(target), before);
}

static void refresh_without_changes(stepped_window& target, HWND window, const wchar_t* filter)
{
    auto* const table = child(window, WC_LISTVIEWW);
    const auto press_key = [table] { SendMessageW(table, WM_KEYDOWN, VK_SHIFT, 0); };
    const auto update_order = [&target, table] {
        PostMessageW(table, WM_KEYDOWN, VK_F5, 0);
        wait_until_shown(target);
    };
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    SetWindowTextW(filter_box(window), filter);
    select(table, 1);
    press_key();
    step(target.engine);
    wait_until_shown(target);
    // Longer than the 127 characters that a status bar once could hold.
    EXPECT_GT(text_of(child(window, STATUSCLASSNAMEW)).size(), 127U);
    expect_no_event(target, press_key);
    expect_no_event(target, [window] { choose_current_interval(window); });
    const int before = count_events(target);
    update_order();
    EXPECT_GT(count_events(target), before);
    expect_no_event(target, update_order);
}

static void refresh_without_changes_with_events(const wchar_t* filter)
{
    clear_key_state();
    run_with_events(
        {EVENT_MIN, EVENT_MAX},
        vector_of<collection_result>(
            {snapshot_of({process(1, "ax", 0), process(2, "bx", 0), process(3, "c", 0)}),
             incomplete({process(1, "ax", 0), process(2, "bx", 0), process(3, "c", 0), process(4, "dx", 0)})}),
        [filter](stepped_window& target, HWND window) { refresh_without_changes(target, window, filter); });
}

static void refresh_all_without_changes()
{
    refresh_without_changes_with_events(L"");
}

static void refresh_filtered_without_changes()
{
    refresh_without_changes_with_events(L"x");
}

TEST(main_window, raises_no_event_for_a_refresh_without_changes)
{
    EXPECT_EXIT(exit_after(refresh_all_without_changes), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

TEST(main_window, raises_no_event_for_a_refresh_without_changes_with_a_filter)
{
    EXPECT_EXIT(exit_after(refresh_filtered_without_changes), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static void hold_and_wait(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    // The rows move at the first of these, and would move again five seconds later.
    show_seconds(target, 4);
    SendMessageW(table, WM_KEYDOWN, VK_DOWN, 0);
    show_seconds(target, 2);
    EXPECT_TRUE(is_order_held(window));
    EXPECT_EQ(shown_and_waiting(window), (std::pair{row_of({L"1", L"2"}), true}));
    // Three seconds after the key.
    show_seconds(target, 1);
    EXPECT_FALSE(is_order_held(window));
    EXPECT_EQ(shown_and_waiting(window), (std::pair{row_of({L"2", L"1", L"3"}), false}));
    show_seconds(target, 2);
    EXPECT_EQ(cell(table, {2, 0}), L"c (new)");
    show_seconds(target, 1);
    EXPECT_EQ(cell(table, {2, 0}), L"c");
}

TEST(main_window, releases_held_rows_and_removes_marks_three_seconds_later)
{
    // In 100 ns ticks: a quarter of one processor for a second.
    constexpr std::int64_t quarter = 2'500'000;
    clear_key_state();
    std::vector<collection_result> results;
    // Then the second process starts to work, and the third one joins, while the rows are held.
    constexpr std::size_t idle_seconds = 5;
    results.assign(idle_seconds, snapshot_of({process(1, "a", 0), process(2, "b", 0)}));
    constexpr int busy_seconds = 6;
    for (const int second : std::views::iota(1, busy_seconds + 1))
    {
        results.emplace_back(snapshot_of({process(1, "a", 0), process(2, "b", second * quarter), process(3, "c", 0)}));
    }
    stepped_window target{.engine = {.results = std::move(results)}};
    run_with(target.window, [&target](HWND window) {
        ASSERT_TRUE(is_signalled(target.engine.idle));
        wait_until_shown(target);
        hold_and_wait(target, window);
    });
}

static auto focus_of(HWND window) -> HWND
{
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    THROW_IF_WIN32_BOOL_FALSE(GetGUIThreadInfo(GetWindowThreadProcessId(window, nullptr), &info));
    return info.hwndFocus;
}

// Uses the control with the focus.
static void press(stepped_window& target, WPARAM key, bool is_alt_down)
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

static auto is_paused(HWND window) -> bool
{
    const bool has_paused_title = text_of(window) == L"Paused - ProcessScope";
    EXPECT_EQ(text_of(pause_button(window)), has_paused_title ? L"&Resume" : L"&Pause");
    EXPECT_EQ(text_of(child(window, STATUSCLASSNAMEW)).ends_with(L"Paused"), has_paused_title);
    return has_paused_title;
}

// Null for a menu window that Windows keeps for later.
static auto menu_in(HWND menu_window) -> HMENU
{
    return std::bit_cast<HMENU>(SendMessageW(menu_window, MN_GETHMENU, 0, 0));
}

// Null if no menu is open.
static auto menu_window(HWND window) -> HWND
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

// Each text, with "* " before an item with a bullet and "- " before a disabled one.
static auto menu_items(HMENU menu) -> std::vector<std::wstring>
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

static void choose_interval(stepped_window& target, WPARAM key)
{
    press(target, 'I', true);
    EXPECT_NE(menu_window(target.window.handle()), nullptr);
    press(target, key, false);
    EXPECT_EQ(menu_window(target.window.handle()), nullptr);
}

static void expect_first_observation(stepped_window& target)
{
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    EXPECT_EQ(cell(child(target.window.handle(), WC_LISTVIEWW), {0, 2}), L"N/A");
}

static void expect_interval(stepped_window& target, std::chrono::milliseconds interval)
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

static void choose_interval_while_paused(stepped_window& target, HWND window)
{
    press(target, 'P', true);
    EXPECT_TRUE(is_paused(window));
    EXPECT_EQ(cell(child(window, WC_LISTVIEWW), {0, 2}), L"0.0%");
    choose_interval(target, '5');
    EXPECT_TRUE(is_paused(window));
    EXPECT_EQ(text_of(interval_button(window)), L"&Interval: 5 seconds  \u{25be}");
    press(target, 'R', true);
    EXPECT_FALSE(is_paused(window));
}

static void use_access_keys(stepped_window& target, HWND window)
{
    expect_first_observation(target);
    expect_interval(target, 1s);
    choose_interval_while_paused(target, window);
    expect_first_observation(target);
    constexpr auto longest = 5s;
    expect_interval(target, longest);
    for (const auto& [key, interval] : {std::pair{'0', 500ms}, std::pair{'1', 1000ms}, std::pair{'2', 2000ms}})
    {
        choose_interval(target, static_cast<WPARAM>(key));
        expect_first_observation(target);
        expect_interval(target, interval);
    }
    // The current one, which starts no new session.
    choose_interval(target, '2');
    EXPECT_EQ(cell(child(window, WC_LISTVIEWW), {0, 2}), L"0.0%");
    EXPECT_EQ(focus_of(window), child(window, WC_LISTVIEWW));
}

// Each session gets two observations of one process.
static void run_sessions_on_own_desktop(std::size_t sessions, const auto& action)
{
    clear_key_state();
    const auto desktop = use_own_desktop();
    std::vector<collection_result> results;
    results.assign(sessions * 2, snapshot_of({process(1, "a", 0)}));
    stepped_window target{.engine = {.results = std::move(results)}};
    run_on_own_desktop(target, desktop, action);
}

static void use_access_keys_on_own_desktop()
{
    constexpr std::size_t sessions = 5;
    run_sessions_on_own_desktop(sessions, use_access_keys);
}

TEST(main_window, pauses_resumes_and_chooses_the_interval_with_access_keys)
{
    EXPECT_EXIT(exit_after(use_access_keys_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

// Whether the open menu is dark. Closes it.
static auto is_menu_dark(stepped_window& target) -> bool
{
    auto* const menu = menu_window(target.window.handle());
    const auto color = menu == nullptr ? CLR_INVALID : center_pixel(menu);
    EXPECT_NE(color, CLR_INVALID);
    press(target, VK_ESCAPE, false);
    return is_dark_pixel(color);
}

static void expect_highlighted_row_with_contrast_theme(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    set_mode(target, color_mode::contrast);
    select(table, 1);
    hover(table, 1);
    expect_row_backgrounds(table, {GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_HIGHLIGHT), GetSysColor(COLOR_WINDOW)});
    EXPECT_EQ(reds_of_name(table, 1).second, GetRValue(GetSysColor(COLOR_HIGHLIGHTTEXT)));
}

static void open_menus_in_light_and_dark(stepped_window& target, HWND window)
{
    expect_first_observation(target);
    const auto expect_menus = [&target, window](bool is_dark) {
        press(target, 'I', true);
        EXPECT_EQ(is_menu_dark(target), is_dark);
        PostMessageW(window, WM_CONTEXTMENU, std::bit_cast<WPARAM>(child(window, WC_LISTVIEWW)), -1);
        wait_until_shown(target);
        EXPECT_EQ(is_menu_dark(target), is_dark);
    };
    for (const bool is_dark : {true, false, true})
    {
        set_colors(target, is_dark);
        expect_menus(is_dark);
    }
    change_appearance(target, {.mode = color_mode::dark, .has_dark_theme = false});
    expect_menus(false);
    set_colors(target, true);
    set_mode(target, color_mode::contrast);
    expect_menus(false);
    expect_highlighted_row_with_contrast_theme(target, window);
    // The table has the focus, whose own mark replaces the outline.
    expect_outline(target, window, false);
}

static void open_menus_in_light_and_dark_on_own_desktop()
{
    clear_key_state();
    const auto desktop = use_own_desktop();
    stepped_window target{.engine = {.results = vector_of<collection_result>(
                                         {snapshot_of({process(1, "a", 0), process(2, "b", 0), process(3, "c", 0)})})}};
    run_on_own_desktop(target, desktop, open_menus_in_light_and_dark);
}

TEST(main_window, opens_menus_in_the_colors_of_the_window)
{
    EXPECT_EXIT(exit_after(open_menus_in_light_and_dark_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

namespace
{
struct used_resources
{
    DWORD drawing_objects = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    DWORD user_objects = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    DWORD handles = [] {
        DWORD count = 0;
        THROW_IF_WIN32_BOOL_FALSE(GetProcessHandleCount(GetCurrentProcess(), &count));
        return count;
    }();
};
} // namespace

static void change_everything(stepped_window& target, HWND window, int rounds, std::counting_semaphore<>& captured)
{
    for (const int round : std::views::iota(0, rounds))
    {
        set_colors(target, round % 2 == 0);
        change_display_scale(window, round % 2 == 0 ? double_dpi : USER_DEFAULT_SCREEN_DPI, suggested_area);
        SendMessageW(window, WM_COMMAND, pause_or_resume_command, 0);
        SendMessageW(window, WM_COMMAND, pause_or_resume_command, 0);
        SetWindowTextW(filter_box(window), round % 2 == 0 ? L"a" : L"b");
        ASSERT_TRUE(is_signalled(captured));
        UpdateWindow(window);
    }
}

static void expect_no_leak(const used_resources& before, const used_resources& after)
{
    // Windows and an ending thread change the counts by a few at any time. A leak in a tenth of the rounds gives more.
    constexpr DWORD few = 9;
    EXPECT_LE(after.drawing_objects, before.drawing_objects + few);
    EXPECT_LE(after.user_objects, before.user_objects + few);
    EXPECT_LE(after.handles, before.handles + few);
}

static void change_everything_on_own_desktop()
{
    clear_key_state();
    // Programs that inspect the windows of the user would add objects to this process.
    const auto desktop = use_own_desktop();
    std::counting_semaphore<> captured{0};
    const auto capture = [&captured] {
        captured.release(1);
        return snapshot_of({process(1, "a", 0)});
    };
    stepped_window target{.engine = {}, .api = {.capture = capture}};
    run_on_own_desktop(target, desktop, [&captured](stepped_window& changed, HWND window) {
        // Windows loads and keeps some things at their first use.
        constexpr int first_rounds = 20;
        constexpr int rounds = 100;
        ASSERT_TRUE(is_signalled(captured));
        change_everything(changed, window, first_rounds, captured);
        const used_resources before;
        change_everything(changed, window, rounds, captured);
        expect_no_leak(before, {});
    });
}

TEST(main_window, keeps_no_resources_after_changes_and_sessions)
{
    EXPECT_EXIT(exit_after(change_everything_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static void move_focus_and_press(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    auto* const pause = pause_button(window);
    auto* const interval = interval_button(window);
    auto* const box = filter_box(window);
    expect_first_observation(target);
    SetWindowTextW(box, L"a");
    EXPECT_EQ(focus_of(window), table);
    // The control with the focus, whether monitoring is paused, and whether the menu is open.
    using window_state = std::tuple<HWND, bool, bool>;
    const auto steps = {std::pair{VK_TAB, window_state{pause, false, false}},
                        std::pair{VK_RETURN, window_state{pause, true, false}},
                        std::pair{VK_ESCAPE, window_state{pause, true, false}},
                        std::pair{VK_SPACE, window_state{pause, false, false}},
                        std::pair{VK_TAB, window_state{interval, false, false}},
                        std::pair{VK_RETURN, window_state{interval, false, true}},
                        std::pair{VK_ESCAPE, window_state{interval, false, false}},
                        std::pair{VK_SPACE, window_state{interval, false, true}},
                        std::pair{VK_ESCAPE, window_state{interval, false, false}},
                        std::pair{VK_TAB, window_state{box, false, false}},
                        std::pair{VK_TAB, window_state{table, false, false}},
                        std::pair{VK_RETURN, window_state{table, false, false}},
                        std::pair{VK_ESCAPE, window_state{table, false, false}}};
    for (const auto& [key, expected] : steps)
    {
        press(target, static_cast<WPARAM>(key), false);
        EXPECT_EQ((window_state{focus_of(window), is_paused(window), menu_window(window) != nullptr}), expected);
    }
    EXPECT_EQ(text_of(box), L"a");
}

static void move_focus_and_press_on_own_desktop()
{
    run_sessions_on_own_desktop(2, move_focus_and_press);
}

TEST(main_window, moves_through_the_command_bar_and_the_table_with_tab)
{
    EXPECT_EXIT(exit_after(move_focus_and_press_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static void leave_filter_box(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    auto* const box = filter_box(window);
    expect_first_observation(target);
    SetWindowTextW(box, L"b");
    // The control with the focus, the filter and the processes that match it.
    using filter_state = std::tuple<HWND, std::wstring, std::vector<std::wstring>>;
    for (const auto& [key, expected] :
         {std::pair{VK_RETURN, filter_state{table, L"b", {}}}, std::pair{VK_DOWN, filter_state{table, L"b", {}}},
          std::pair{VK_ESCAPE, filter_state{table, L"", row_of({L"1"})}}})
    {
        SendMessageW(window, WM_COMMAND, go_to_filter_box, 0);
        EXPECT_EQ(focus_of(window), box);
        press(target, static_cast<WPARAM>(key), false);
        EXPECT_EQ((filter_state{focus_of(window), text_of(box), pids(table)}), expected);
    }
    press(target, VK_DOWN, false);
    EXPECT_EQ(position(table), (std::pair{0, 0}));
}

static void leave_filter_box_on_own_desktop()
{
    run_sessions_on_own_desktop(1, leave_filter_box);
}

TEST(main_window, leaves_the_filter_box_with_enter_down_and_esc_and_clears_it_only_with_esc)
{
    EXPECT_EXIT(exit_after(leave_filter_box_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static void leave_and_return(HWND window, HWND other)
{
    auto* const control = GetFocus();
    SetActiveWindow(other);
    EXPECT_EQ(GetFocus(), other);
    SetActiveWindow(window);
    EXPECT_EQ(GetFocus(), control);
    ShowWindow(window, SW_MINIMIZE);
    EXPECT_NE(GetFocus(), control);
    ShowWindow(window, SW_RESTORE);
    EXPECT_EQ(GetFocus(), control);
}

static void return_to_focused_control()
{
    const auto desktop = use_own_desktop();
    const main_window window{quiet_api(), {}, fixed_settings()};
    auto* const handle = window.handle();
    const wil::unique_hwnd other{CreateWindowExW(0, WC_STATICW, nullptr, WS_POPUP | WS_VISIBLE, 0, 0, 1, 1, nullptr,
                                                 nullptr, wil::GetModuleInstanceHandle(), nullptr)};
    ShowWindow(handle, SW_SHOWNORMAL);
    EXPECT_EQ(GetFocus(), child(handle, WC_LISTVIEWW));
    for (auto* const control :
         {interval_button(handle), filter_box(handle), child(handle, WC_LISTVIEWW), pause_button(handle)})
    {
        SetFocus(control);
        leave_and_return(handle, other.get());
    }
}

TEST(main_window, returns_to_the_control_that_had_the_focus)
{
    EXPECT_EXIT(exit_after(return_to_focused_control), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static void expect_button(HWND button, const wchar_t* name)
{
    CONTROLTYPEID role = 0;
    THROW_IF_FAILED(element_of(button)->get_CurrentControlType(&role));
    EXPECT_EQ(role, UIA_ButtonControlTypeId);
    EXPECT_STREQ(accessible_name(button).get(), name);
}

static void open_menu_through_ui_automation(stepped_window& target, HWND window)
{
    const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
    expect_first_observation(target);
    expect_button(pause_button(window), L"Pause");
    expect_button(interval_button(window), L"Interval: 1 second");
    wil::com_ptr<IUIAutomationInvokePattern> pattern;
    THROW_IF_FAILED(
        element_of(interval_button(window))->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(&pattern)));
    // UI Automation also activates the button. A busy window gets the press before the activation.
    PostMessageW(window, hold_message, 0, 0);
    THROW_IF_FAILED(pattern->Invoke());
    target.released.release(1);
    // The first wait covers the press, and the second one the message that opens the menu.
    wait_until_shown(target);
    wait_until_shown(target);
    auto* const menu = menu_window(window);
    ASSERT_NE(menu, nullptr);
    EXPECT_EQ(menu_items(menu_in(menu)), row_of({L"&0.5 seconds", L"* &1 second", L"&2 seconds", L"&5 seconds"}));
    press(target, '2', false);
    expect_button(interval_button(window), L"Interval: 2 seconds");
    // Closing the window also closes the menu.
    press(target, 'I', true);
    EXPECT_NE(menu_window(window), nullptr);
}

static void open_menu_on_own_desktop()
{
    run_sessions_on_own_desktop(2, open_menu_through_ui_automation);
}

TEST(main_window, opens_the_interval_menu_through_ui_automation)
{
    EXPECT_EXIT(exit_after(open_menu_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

// Does the same as a press, without the focus.
static void click(HWND button)
{
    SendMessageW(GetParent(button), WM_COMMAND, static_cast<WPARAM>(GetDlgCtrlID(button)),
                 std::bit_cast<LPARAM>(button));
}

namespace
{
struct held_captures
{
    std::counting_semaphore<> started{0};
    std::counting_semaphore<> finished{0};
};
} // namespace

static void pause_and_resume_during_capture(stepped_window& target, held_captures& captures)
{
    auto* const window = target.window.handle();
    const auto finish = wil::scope_exit([&captures] { captures.finished.release(2); });
    ASSERT_TRUE(is_signalled(captures.started));
    click(pause_button(window));
    EXPECT_EQ(text_of(window), L"Paused - ProcessScope");
    EXPECT_EQ(text_of(child(window, STATUSCLASSNAMEW)), L"Paused");
    click(pause_button(window));
    captures.finished.release(1);
    // The second capture starts after the first one has returned.
    ASSERT_TRUE(is_signalled(captures.started));
    wait_until_shown(target);
    EXPECT_EQ(cells(child(window, WC_LISTVIEWW)).size(), 0U);
}

TEST(main_window, pauses_at_once_and_discards_the_running_capture)
{
    held_captures captures;
    const auto capture = [&captures] {
        captures.started.release(1);
        EXPECT_TRUE(is_signalled(captures.finished));
        return snapshot_of({process(1, "a", 0)});
    };
    stepped_window target{.engine = {}, .api = {.capture = capture}};
    run_with(target.window,
             [&target, &captures](HWND /*window*/) { pause_and_resume_during_capture(target, captures); });
}

static void use_paused_table(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    step(target.engine);
    wait_until_shown(target);
    step(target.engine);
    wait_until_shown(target);
    click(pause_button(window));
    EXPECT_EQ(cell(table, {0, 1}), L"1");
    SendMessageW(table, WM_VSCROLL, SB_BOTTOM, 0);
    EXPECT_GT(SendMessageW(table, LVM_GETTOPINDEX, 0, 0), 0);
    EXPECT_FALSE(is_order_held(window));
    PostMessageW(table, WM_KEYDOWN, VK_F5, 0);
    wait_until_shown(target);
    EXPECT_EQ(cell(table, {0, 1}), L"100");
    EXPECT_EQ(target.engine.captures, 3U);
}

TEST(main_window, scrolls_and_updates_the_row_order_while_paused)
{
    constexpr std::uint32_t last = 100;
    constexpr std::int64_t ticks = 2'500'000;
    collected_snapshot before;
    for (const auto pid : std::views::iota(1U, last + 1))
    {
        before.rows.push_back(process(pid, "a", 0));
    }
    auto after = before;
    after.rows.back().user_time = ticks;
    stepped_window target{.engine = {.results = vector_of<collection_result>({before, before, after})}};
    clear_key_state();
    run_with(target.window, [&target](HWND window) { use_paused_table(target, window); });
}

static void clear_clipboard()
{
    const auto clipboard = wil::open_clipboard(nullptr);
    THROW_LAST_ERROR_IF(!clipboard);
    THROW_IF_WIN32_BOOL_FALSE(EmptyClipboard());
}

// Runs the window with a menu and a clipboard that the user does not share. There is also no sound.
static void run_on_own_window_station(std::vector<collection_result> results, const auto& action)
{
    // Windows gives all test processes of a user the same window station.
    const wil::unique_mutex mutex{L"ProcessScopeTests"};
    const auto turn = mutex.acquire(nullptr, INFINITE, FALSE);
    const wil::unique_hwinsta station{CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr)};
    THROW_IF_WIN32_BOOL_FALSE(SetProcessWindowStation(station.get()));
    const auto desktop = use_own_desktop();
    clear_clipboard();
    stepped_window target{.engine = {.results = std::move(results)}};
    run_on_own_desktop(target, desktop, [&action](stepped_window& shown, HWND window) {
        ASSERT_TRUE(is_signalled(shown.engine.idle));
        wait_until_shown(shown);
        action(shown, window);
    });
}

static void expect_open_menu(stepped_window& target, bool is_open)
{
    // The key can post a character or a message for the menu.
    wait_until_shown(target);
    wait_until_shown(target);
    EXPECT_EQ(menu_window(target.window.handle()) != nullptr, is_open);
}

static void type_in_menu(stepped_window& target, std::initializer_list<int> keys)
{
    for (const int key : keys)
    {
        PostMessageW(target.window.handle(), WM_KEYDOWN, static_cast<WPARAM>(key), 0);
    }
    expect_open_menu(target, false);
}

// Also closes the menu.
static void expect_items(stepped_window& target, bool can_copy)
{
    expect_open_menu(target, true);
    auto* const menu = menu_in(menu_window(target.window.handle()));
    EXPECT_EQ(menu_items(menu),
              row_of({can_copy ? L"Copy\tCtrl+C" : L"- Copy\tCtrl+C", L"Sort by", L"Update row order\tF5"}));
    EXPECT_EQ(menu_items(GetSubMenu(menu, 1)),
              row_of({L"Name", L"PID", L"* CPU", L"Working Set (MiB)", L"Private Bytes (MiB)"}));
    EXPECT_TRUE(is_order_held(target.window.handle()));
    type_in_menu(target, {VK_ESCAPE});
}

static void right_click(HWND control, POINT place)
{
    const auto point = MAKELPARAM(place.x, place.y);
    PostMessageW(control, WM_RBUTTONDOWN, MK_RBUTTON, point);
    PostMessageW(control, WM_RBUTTONUP, 0, point);
}

static void right_click_row(HWND table, int row)
{
    const auto area = row_area(table, row);
    right_click(table, {.x = area.right - 1, .y = (area.top + area.bottom) / 2});
}

static void open_menu_with_mouse(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    right_click_row(table, 1);
    expect_items(target, true);
    EXPECT_EQ(position(table), (std::pair{1, 1}));
    constexpr LONG inside = 8;
    right_click(child(table, WC_HEADERW), {.x = inside, .y = inside});
    expect_items(target, false);
    EXPECT_EQ(position(table), (std::pair{1, 1}));
    right_click(table, {.x = inside, .y = row_area(table, 1).bottom + inside});
    expect_items(target, false);
}

static auto two_processes() -> std::vector<collection_result>
{
    return vector_of<collection_result>({snapshot_of({process(1, "a", 0), process(2, "b", 0)})});
}

static void open_menu_with_mouse_on_own_window_station()
{
    clear_key_state();
    run_on_own_window_station(two_processes(), open_menu_with_mouse);
}

TEST(main_window, opens_a_menu_for_a_right_clicked_row_a_header_and_empty_space)
{
    EXPECT_EXIT(exit_after(open_menu_with_mouse_on_own_window_station), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static void open_menu_with_shift_f10(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    for (const bool is_selected : {false, true})
    {
        PostMessageW(table, WM_SYSKEYDOWN, VK_F10, 0);
        expect_items(target, is_selected);
        select(table, 1);
    }
}

static void open_menu_with_shift_f10_on_own_window_station()
{
    hold_key(VK_SHIFT);
    run_on_own_window_station(two_processes(), open_menu_with_shift_f10);
}

TEST(main_window, opens_the_menu_of_the_selected_row_with_shift_f10)
{
    EXPECT_EXIT(exit_after(open_menu_with_shift_f10_on_own_window_station), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

// Asks for the menu of the selected row, as Windows does for the Menu key, and types the first characters of its items.
static void choose(stepped_window& target, std::initializer_list<int> keys)
{
    auto* const table = child(target.window.handle(), WC_LISTVIEWW);
    PostMessageW(table, WM_CONTEXTMENU, std::bit_cast<WPARAM>(table), -1);
    expect_open_menu(target, true);
    type_in_menu(target, keys);
}

// Empty if there is no text.
static auto clipboard_text() -> std::wstring
{
    const auto clipboard = wil::open_clipboard(nullptr);
    THROW_LAST_ERROR_IF(!clipboard);
    auto* const data = GetClipboardData(CF_UNICODETEXT);
    if (data == nullptr)
    {
        return {};
    }
    const wil::unique_hglobal_locked locked{data};
    return static_cast<const wchar_t*>(locked.get());
}

static void sort_with_menu(stepped_window& target, HWND table)
{
    choose(target, {'S', 'N'});
    EXPECT_EQ(sort_arrows(table), vector_of({1, 0, 0, 0, 0}));
    EXPECT_EQ(pids(table), row_of({L"1", L"2"}));
    choose(target, {'S', 'N'});
    EXPECT_EQ(sort_arrows(table), vector_of({-1, 0, 0, 0, 0}));
    EXPECT_EQ(pids(table), row_of({L"2", L"1"}));
}

static void use_menu_while_process_ends(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    sort_with_menu(target, table);
    right_click_row(table, 0);
    expect_open_menu(target, true);
    step(target.engine);
    wait_until_shown(target);
    const auto ended = row_of({L"b (ended)", L"2", L"", L"", L""});
    EXPECT_EQ(cells(table), vector_of({ended, row_of({L"a", L"1", L"0.0%", L"1.0", L"2.0"})}));
    type_in_menu(target, {'C'});
    EXPECT_EQ(clipboard_text(), L"b (ended)\t2\t\t\t");
    choose(target, {'U'});
    EXPECT_EQ(pids(table), row_of({L"3", L"2", L"1"}));
    // Closing the window also closes the menu.
    right_click_row(table, 0);
    expect_open_menu(target, true);
}

static void use_menu_on_own_window_station()
{
    clear_key_state();
    auto results = two_processes();
    results.emplace_back(snapshot_of({process(1, "a", 0), process(3, "c", 0)}));
    run_on_own_window_station(std::move(results), use_menu_while_process_ends);
}

TEST(main_window, sorts_updates_and_copies_a_process_that_ends_while_the_menu_is_open)
{
    EXPECT_EXIT(exit_after(use_menu_on_own_window_station), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static auto press_ctrl_c_in(stepped_window& target, HWND control) -> std::wstring
{
    PostMessageW(control, WM_KEYDOWN, 'C', 0);
    wait_until_shown(target);
    // The key posts a character to the box.
    wait_until_shown(target);
    return clipboard_text();
}

// Without the focus in the table.
static auto press_ctrl_c(stepped_window& target) -> std::wstring
{
    return press_ctrl_c_in(target, child(target.window.handle(), STATUSCLASSNAMEW));
}

static void press_ctrl_c_while_blocked(stepped_window& target)
{
    const auto blocked = wil::open_clipboard(nullptr);
    ASSERT_TRUE(blocked);
    PostMessageW(target.window.handle(), WM_KEYDOWN, 'C', 0);
    wait_until_shown(target);
}

static void copy_with_shortcut(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    EXPECT_EQ(press_ctrl_c(target), L"");
    select(table, 0);
    const auto* const first = L"a\t1\tN/A\t1.0\t2.0";
    EXPECT_EQ(press_ctrl_c(target), first);
    EXPECT_EQ(target.failed_copies, 0);
    select(table, 1);
    press_ctrl_c_while_blocked(target);
    EXPECT_EQ(target.failed_copies, 1);
    EXPECT_EQ(clipboard_text(), first);
    EXPECT_EQ(press_ctrl_c(target), L"b\t2\tN/A\t1.0\t2.0");
}

static void copy_from_filter_box(stepped_window& target, HWND window)
{
    auto* const box = filter_box(window);
    select(child(window, WC_LISTVIEWW), 1);
    SetWindowTextW(box, L" b");
    EXPECT_EQ(press_ctrl_c_in(target, box), L"");
    SendMessageW(box, EM_SETSEL, 0, -1);
    EXPECT_EQ(press_ctrl_c_in(target, box), L" b");
    EXPECT_EQ(press_ctrl_c(target), L"b\t2\tN/A\t1.0\t2.0");
}

static void copy_on_own_window_station()
{
    hold_key(VK_CONTROL);
    run_on_own_window_station(two_processes(), copy_with_shortcut);
}

TEST(main_window, copies_the_selected_row_with_ctrl_c_unless_the_clipboard_is_blocked)
{
    EXPECT_EXIT(exit_after(copy_on_own_window_station), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static void copy_from_filter_box_on_own_window_station()
{
    hold_key(VK_CONTROL);
    run_on_own_window_station(two_processes(), copy_from_filter_box);
}

TEST(main_window, copies_the_selected_text_of_the_filter_box_with_ctrl_c)
{
    EXPECT_EXIT(exit_after(copy_from_filter_box_on_own_window_station), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static void paste_and_undo(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    auto* const box = filter_box(window);
    SetWindowTextW(box, L"b");
    SendMessageW(window, WM_COMMAND, go_to_filter_box, 0);
    EXPECT_EQ(press_ctrl_c_in(target, box), L"b");
    SetWindowTextW(box, L"");
    PostMessageW(box, WM_KEYDOWN, 'V', 0);
    wait_until_shown(target);
    wait_until_shown(target);
    EXPECT_EQ(text_of(box), L"b");
    EXPECT_EQ(pids(table), row_of({L"2"}));
    PostMessageW(box, WM_KEYDOWN, 'Z', 0);
    wait_until_shown(target);
    wait_until_shown(target);
    EXPECT_EQ(text_of(box), L"");
    EXPECT_EQ(pids(table), row_of({L"1", L"2"}));
}

static void paste_and_undo_on_own_window_station()
{
    hold_key(VK_CONTROL);
    run_on_own_window_station(two_processes(), paste_and_undo);
}

TEST(main_window, pastes_and_undoes_in_the_filter_box_with_ctrl_v_and_ctrl_z)
{
    EXPECT_EXIT(exit_after(paste_and_undo_on_own_window_station), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static void show_hint_with_focus(stepped_window& /*target*/, HWND window)
{
    SendMessageW(window, WM_COMMAND, go_to_filter_box, 0);
    EXPECT_EQ(focus_of(window), filter_box(window));
    expect_readable_filter_box(window, false);
}

static void show_hint_with_focus_on_own_desktop()
{
    run_sessions_on_own_desktop(1, show_hint_with_focus);
}

TEST(main_window, keeps_the_hint_while_the_filter_box_has_the_focus)
{
    EXPECT_EXIT(exit_after(show_hint_with_focus_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

// Returns the control with the focus and the selected part of the filter.
static auto press_and_get_selection(stepped_window& target, WPARAM key) -> std::pair<HWND, LRESULT>
{
    auto* const window = target.window.handle();
    SendMessageW(filter_box(window), EM_SETSEL, 0, 0);
    press(target, key, false);
    return {focus_of(window), SendMessageW(filter_box(window), EM_GETSEL, 0, 0)};
}

static void reach_filter_box(stepped_window& target, HWND window)
{
    auto* const box = filter_box(window);
    SetWindowTextW(box, L"text");
    const std::pair<HWND, LRESULT> all_in_box{box, MAKELONG(0, 4)};
    for (const auto& [start, tabs] : {std::pair{child(window, WC_LISTVIEWW), 0}, std::pair{box, 0},
                                      std::pair{pause_button(window), 2}, std::pair{interval_button(window), 3}})
    {
        for ([[maybe_unused]] const auto tab : std::views::iota(0, tabs))
        {
            press(target, VK_TAB, false);
        }
        EXPECT_EQ(focus_of(window), start);
        EXPECT_EQ(press_and_get_selection(target, 'F'), all_in_box);
    }
    EXPECT_EQ(press_and_get_selection(target, 'A'), all_in_box);
    EXPECT_EQ(text_of(box), L"text");
}

static void reach_filter_box_on_own_desktop()
{
    hold_key(VK_CONTROL);
    run_with_focus(vector_of<collection_result>({snapshot_of({process(1, "a", 0)})}), reach_filter_box);
}

TEST(main_window, reaches_the_filter_box_and_selects_its_text_with_ctrl_f)
{
    EXPECT_EXIT(exit_after(reach_filter_box_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

namespace
{
struct shown_message
{
    std::wstring_view title;
    COLORREF background;
    COLORREF dark_background;
    std::wstring_view start;
    std::wstring_view end;
    bool is_new = true;
};

struct message_step
{
    collection_result result;
    shown_message expected;
};
} // namespace

static auto message_steps() -> std::vector<message_step>
{
    constexpr auto yellow = RGB(0xFF, 0xF4, 0xCE);
    constexpr auto dark_yellow = RGB(0x43, 0x35, 0x19);
    constexpr auto red = RGB(0xFD, 0xE7, 0xE9);
    constexpr auto dark_red = RGB(0x44, 0x27, 0x26);
    constexpr auto green = RGB(0xDF, 0xF6, 0xDD);
    constexpr auto dark_green = RGB(0x2B, 0x3D, 0x1B);
    const collection_result normal = snapshot_of({process(1, "a", 0), process(2, "b", 0)});
    const collection_result bare =
        collected_snapshot{.rows = vector_of<process_row>(
                               {{.info = {.pid = 1, .executable = "a"}}, {.info = {.pid = 2, .executable = "b"}}}),
                           .cause = denied};
    const shown_message recovered{.title = L"ProcessScope",
                                  .background = green,
                                  .dark_background = dark_green,
                                  .start = L"Monitoring has ",
                                  .end = L"recovered."};
    const shown_message without_memory{.title = L"Degraded - ProcessScope",
                                       .background = yellow,
                                       .dark_background = dark_yellow,
                                       .start = L"CPU Usage and memory are unavailable. ",
                                       .end = L"Cause: NtQuerySystemInformation (NTSTATUS 0xffffffff)"};
    auto still_without_memory = without_memory;
    still_without_memory.is_new = false;
    constexpr auto causes = L" Causes: NtQuerySystemInformation exhausted eight attempts (NTSTATUS 0xc0000004); "
                            L"CreateToolhelp32Snapshot failed (Windows error 5)";
    const shown_message nothing_to_show{.title = L"Failed - ProcessScope",
                                        .background = red,
                                        .dark_background = dark_red,
                                        .start = L"Could not read the process list. There is nothing to show yet.",
                                        .end = causes};
    auto old_table = nothing_to_show;
    old_table.start = L"Could not read the process list. The table shows processes from ";
    return vector_of<message_step>({{.result = failed(), .expected = nothing_to_show},
                                    {.result = normal, .expected = recovered},
                                    {.result = bare, .expected = without_memory},
                                    {.result = bare, .expected = still_without_memory},
                                    {.result = failed(), .expected = old_table},
                                    {.result = normal, .expected = recovered}});
}

// Nothing else tells when the worker has handed over an error.
static void wait_until_stopped(stepped_window& target)
{
    const auto end = std::chrono::steady_clock::now() + deadline;
    while (text_of(target.window.handle()) != L"Stopped - ProcessScope")
    {
        ASSERT_LT(std::chrono::steady_clock::now(), end);
        wait_until_shown(target);
    }
}

static void run_with_messages(const auto& action)
{
    const auto steps = message_steps();
    std::vector<collection_result> results;
    std::ranges::transform(steps, std::back_inserter(results), &message_step::result, {});
    // For the failure that the window does not see, and the recovery from it.
    results.push_back(failed());
    results.push_back(steps.back().result);
    stepped_window target{.engine = {.results = std::move(results)}};
    run_with(target.window, [&target, &action](HWND window) {
        ASSERT_TRUE(is_signalled(target.engine.idle));
        wait_until_shown(target);
        action(target, window);
    });
}

static void step_through_messages(stepped_window& target, HWND window, const auto& action)
{
    const auto steps = message_steps();
    for (const auto& [result, expected] : steps | std::views::drop(1))
    {
        step(target.engine);
        wait_until_shown(target);
        action(target, window, expected);
    }
    PostMessageW(window, hold_message, 0, 0);
    step(target.engine);
    step(target.engine);
    target.released.release(1);
    wait_until_shown(target);
    auto missed = steps.back().expected;
    missed.start = L"Some captures failed or were incomplete. ";
    action(target, window, missed);
}

// Without a further result, the engine throws.
static void stop_by_error(stepped_window& target)
{
    target.engine.due.release(1);
    wait_until_stopped(target);
}

static auto stopped_message() -> shown_message
{
    return {.title = L"Stopped - ProcessScope",
            .background = RGB(0xFD, 0xE7, 0xE9),
            .dark_background = RGB(0x44, 0x27, 0x26),
            .start =
                L"Monitoring has stopped because of an error. Resume to try again. The table shows processes from ",
            .end = L" Cause: invalid vector subscript"};
}

static void expect_bar_colors(stepped_window& target, HWND window, const shown_message& expected)
{
    // Windows cannot print this control by itself.
    const auto whole = area_of(window);
    const auto place = area_of(message_bar(window));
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

static void expect_message(stepped_window& target, HWND window, const shown_message& expected)
{
    auto* const bar = message_bar(window);
    ASSERT_NE(bar, nullptr);
    const auto text = text_of(bar);
    EXPECT_EQ(text.substr(0, expected.start.size()), expected.start);
    EXPECT_TRUE(text.ends_with(expected.end));
    EXPECT_EQ(text_of(window), expected.title);
    expect_bar_colors(target, window, expected);
}

TEST(main_window, shows_each_message_in_the_bar_and_the_title)
{
    run_with_messages([](stepped_window& target, HWND window) {
        expect_message(target, window, message_steps().front().expected);
        step_through_messages(target, window, expect_message);
        // Pausing removes a recovery message.
        click(pause_button(window));
        EXPECT_EQ(message_bar(window), nullptr);
        EXPECT_EQ(area_of(child(window, WC_LISTVIEWW)).bottom, area_of(child(window, STATUSCLASSNAMEW)).top);
        EXPECT_TRUE(is_paused(window));
    });
}

// Started by hand, to look at the message bar. One of the messages wraps.
TEST(main_window, DISABLED_shows_each_message_for_five_seconds)
{
    run_with_messages([](stepped_window& target, HWND window) {
        const auto show = [](stepped_window& changed, HWND shown, const shown_message& expected) {
            expect_message(changed, shown, expected);
            constexpr DWORD reading_milliseconds = 2'500;
            Sleep(reading_milliseconds);
            set_colors(changed, true);
            Sleep(reading_milliseconds);
        };
        show(target, window, message_steps().front().expected);
        step_through_messages(target, window, show);
        stop_by_error(target);
        show(target, window, stopped_message());
    });
}

namespace
{
struct announcements
{
    std::vector<std::wstring> texts;
    std::counting_semaphore<> arrived{0};
};

class announcement_listener
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IUIAutomationEventHandler>
{
  public:
    explicit announcement_listener(announcements& heard) : target{&heard} {}

    auto STDMETHODCALLTYPE HandleAutomationEvent(IUIAutomationElement* sender, EVENTID /*event*/) noexcept
        -> HRESULT override
    try
    {
        wil::unique_bstr name;
        const auto result = sender->get_CurrentName(&name);
        target->texts.emplace_back(name ? name.get() : L"");
        target->arrived.release(1);
        return result;
    }
    catch (...)
    {
        return wil::ResultFromCaughtException();
    }

  private:
    announcements* target;
};
} // namespace

// Listens to the whole window, including the status line, whose text changes with each step.
static void compare_announcements(stepped_window& target, HWND window)
{
    const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
    const auto automation = wil::CoCreateInstance<CUIAutomation8, IUIAutomation>(CLSCTX_INPROC_SERVER);
    announcements heard;
    const auto listener = Microsoft::WRL::Make<announcement_listener>(heard);
    THROW_IF_FAILED(automation->AddAutomationEventHandler(UIA_LiveRegionChangedEventId, element_of(window).get(),
                                                          TreeScope_Subtree, nullptr, listener.Get()));
    std::vector<std::wstring> expected_texts;
    step_through_messages(
        target, window,
        [&heard, &expected_texts](stepped_window& /*target*/, HWND shown, const shown_message& expected) {
            if (expected.is_new)
            {
                EXPECT_TRUE(is_signalled(heard.arrived));
                expected_texts.push_back(text_of(message_bar(shown)));
            }
        });
    stop_by_error(target);
    EXPECT_TRUE(is_signalled(heard.arrived));
    expected_texts.push_back(text_of(message_bar(window)));
    LiveSetting setting = Off;
    THROW_IF_FAILED(element_of(message_bar(window)).query<IUIAutomationElement2>()->get_CurrentLiveSetting(&setting));
    EXPECT_EQ(setting, Polite);
    THROW_IF_FAILED(automation->RemoveAllEventHandlers());
    EXPECT_EQ(heard.texts, expected_texts);
}

namespace
{
class notification_listener
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IUIAutomationNotificationEventHandler>
{
  public:
    explicit notification_listener(announcements& heard) : target{&heard} {}

    auto STDMETHODCALLTYPE HandleNotificationEvent(IUIAutomationElement* /*sender*/, NotificationKind /*kind*/,
                                                   NotificationProcessing processing, BSTR text,
                                                   BSTR /*activity*/) noexcept -> HRESULT override
    try
    {
        EXPECT_EQ(processing, NotificationProcessing_MostRecent);
        target->texts.emplace_back(text);
        target->arrived.release(1);
        return S_OK;
    }
    catch (...)
    {
        return wil::ResultFromCaughtException();
    }

  private:
    announcements* target;
};
} // namespace

// Needs COM on the calling thread. Hears the notifications of the window until the result is gone.
static auto listen_to_notifications(HWND window, announcements& heard) -> wil::com_ptr<IUIAutomation5>
{
    auto automation = wil::CoCreateInstance<CUIAutomation8, IUIAutomation5>(CLSCTX_INPROC_SERVER);
    const auto listener = Microsoft::WRL::Make<notification_listener>(heard);
    THROW_IF_FAILED(
        automation->AddNotificationEventHandler(element_of(window).get(), TreeScope_Subtree, nullptr, listener.Get()));
    return automation;
}

static void change_filter_and_listen(stepped_window& target, HWND window)
{
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
    announcements heard;
    const auto automation = listen_to_notifications(window, heard);
    const auto type_and_hear = [&target, &heard](int character) {
        type_in_box(target, {character});
        EXPECT_TRUE(is_signalled(heard.arrived));
    };
    type_and_hear('C');
    type_and_hear('H');
    // Neither the same filter nor an observation announces anything.
    type_in_box(target, {' '});
    show_next(target);
    EXPECT_TRUE(text_of(child(window, STATUSCLASSNAMEW)).starts_with(L"Processes: 2 of 4  "));
    type_in_box(target, {'\b'});
    type_and_hear('\b');
    PostMessageW(window, WM_COMMAND, go_to_filter_box, 0);
    PostMessageW(filter_box(window), WM_KEYDOWN, VK_ESCAPE, 0);
    EXPECT_TRUE(is_signalled(heard.arrived));
    THROW_IF_FAILED(automation->RemoveAllEventHandlers());
    EXPECT_EQ(heard.texts, row_of({L"2 of 3 processes", L"1 of 3 processes", L"3 of 4 processes", L"4 processes"}));
}

// On the shared desktop, a listener in the process of the window can hear each notification twice.
static void change_filter_and_listen_on_own_desktop()
{
    clear_key_state();
    run_with_focus(vector_of<collection_result>(
                       {snapshot_of({process(1, "chrome.exe", 0), process(2, "cmd.exe", 0), process(3, "a", 0)}),
                        snapshot_of({process(1, "chrome.exe", 0), process(2, "cmd.exe", 0), process(3, "a", 0),
                                     process(4, "ch", 0)})}),
                   change_filter_and_listen);
}

TEST(main_window, announces_the_number_of_matches_once_after_each_change_of_the_filter)
{
    EXPECT_EXIT(exit_after(change_filter_and_listen_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

TEST(main_window, announces_each_new_message_once)
{
    run_with_messages(compare_announcements);
}

static void refresh_with_lasting_problem(stepped_window& target, HWND window)
{
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    show_next(target);
    click_first_header(child(window, WC_LISTVIEWW));
    choose_current_interval(window);
    click(pause_button(window));
    click(pause_button(window));
    // Of the new session, with the same problem.
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    wait_until_shown(target);
    EXPECT_NE(message_bar(window), nullptr);
    EXPECT_EQ(target.heard_events, 1);
}

static void refresh_with_lasting_problem_and_events()
{
    clear_key_state();
    constexpr std::size_t observations = 3;
    std::vector<collection_result> results;
    results.assign(observations, incomplete({process(1, "a", 0)}));
    run_with_events({EVENT_OBJECT_LIVEREGIONCHANGED, EVENT_OBJECT_LIVEREGIONCHANGED}, std::move(results),
                    refresh_with_lasting_problem);
}

TEST(main_window, announces_a_lasting_problem_once_across_refreshes)
{
    EXPECT_EXIT(exit_after(refresh_with_lasting_problem_and_events), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static void choose_interval_while_stopped(stepped_window& target, HWND window)
{
    expect_message(target, window, stopped_message());
    EXPECT_EQ(text_of(pause_button(window)), L"&Resume");
    EXPECT_EQ(cell(child(window, WC_LISTVIEWW), {0, 2}), L"0.0%");
    const auto captures = target.engine.captures;
    SendMessageW(window, WM_COMMAND, first_interval_command + interval_choices.size() - 1, 0);
    EXPECT_EQ(text_of(interval_button(window)), L"&Interval: 5 seconds  \u{25be}");
    expect_message(target, window, stopped_message());
    EXPECT_EQ(target.engine.captures, captures);
}

static void resume_after_an_error(stepped_window& target, HWND window)
{
    expect_first_observation(target);
    expect_interval(target, 1s);
    stop_by_error(target);
    choose_interval_while_stopped(target, window);
    // The new session gets the same results again.
    target.engine.captures = 0;
    click(pause_button(window));
    EXPECT_EQ(message_bar(window), nullptr);
    EXPECT_FALSE(is_paused(window));
    expect_first_observation(target);
    constexpr auto chosen = 5s;
    expect_interval(target, chosen);
    EXPECT_EQ(message_bar(window), nullptr);
}

TEST(main_window, resumes_after_an_engine_error)
{
    const collection_result result = snapshot_of({process(1, "a", 0)});
    stepped_window target{.engine = {.results = vector_of({result, result})}};
    run_with(target.window, [&target](HWND window) { resume_after_an_error(target, window); });
}

TEST(main_window, shows_an_accented_engine_error_unchanged)
{
    static constexpr auto cause = L"Mem\u{f3}ria insuficiente. A\u{e7}\u{e3}o n\u{e3}o conclu\u{ed}da.";
    const auto capture = [] -> collection_result {
        // In the code page of the process, like the texts from Windows in exceptions.
        throw std::invalid_argument{std::filesystem::path{std::wstring{cause}}.string()};
    };
    stepped_window target{.engine = {}, .api = {.capture = capture}};
    run_with(target.window, [&target](HWND window) {
        wait_until_stopped(target);
        EXPECT_EQ(text_of(message_bar(window)),
                  std::wstring{L"Monitoring has stopped because of an error. Resume to try again. Cause: "} + cause);
    });
}

TEST(main_window, closes_with_a_wake_up_and_changed_settings_still_queued)
{
    stepped_engine engine{.results = vector_of<collection_result>({snapshot_of({})})};
    main_window window{stepped_api(engine), {}, fixed_settings()};
    ASSERT_TRUE(is_signalled(engine.idle));
    PostMessageW(window.handle(), settings_changed, 0, 0);
    SendMessageW(window.handle(), WM_CLOSE, 0, 0);
    window.run(SW_SHOWNOACTIVATE);
    EXPECT_EQ(window.handle(), nullptr);
}

static void close_with_open_menu()
{
    clear_key_state();
    const auto desktop = use_own_desktop();
    // The message bar is one of the controls that no longer exist when the menu returns.
    stepped_window target{.engine = {.results = vector_of<collection_result>({incomplete({process(1, "a", 0)})})}};
    run_on_own_desktop(target, desktop, [](stepped_window& shown, HWND window) {
        ASSERT_TRUE(is_signalled(shown.engine.idle));
        wait_until_shown(shown);
        PostMessageW(window, WM_CONTEXTMENU, std::bit_cast<WPARAM>(child(window, WC_LISTVIEWW)), -1);
        expect_open_menu(shown, true);
    });
}

TEST(main_window, closes_without_an_error_while_the_table_menu_is_open)
{
    EXPECT_EXIT(exit_after(close_with_open_menu), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

TEST(main_window, closes_while_observations_keep_arriving)
{
    std::counting_semaphore<> captured{0};
    std::atomic<std::chrono::steady_clock::time_point> now;
    const auto capture = [&captured] {
        captured.release(1);
        return snapshot_of({process(1, "a", 0)});
    };
    const auto wait = [&now](const std::stop_token& /*stop*/, std::chrono::steady_clock::time_point time) {
        now = time;
    };
    const auto read = [&now] -> std::chrono::steady_clock::time_point { return now; };
    main_window window{{.capture = capture, .clock = {.now = read, .wait = wait}}, {}, fixed_settings()};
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
    std::atomic has_returned = false;
    const auto capture = [&started, &closing, &has_returned] {
        started.release(1);
        EXPECT_TRUE(is_signalled(closing));
        has_returned = true;
        return snapshot_of({});
    };
    main_window window{{.capture = capture},
                       [&closing](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
                           if (message == WM_CLOSE)
                           {
                               closing.release(1);
                           }
                           return std::nullopt;
                       },
                       fixed_settings()};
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
            // Until the queue is full.
        }
        THROW_WIN32(ERROR_ACCESS_DENIED);
    };
    const main_window window{{.capture = capture}, {}, fixed_settings()};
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

static void run_program(const auto& action)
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
    action(window);
    PostMessageW(window, WM_CLOSE, 0, 0);
    ASSERT_EQ(WaitForSingleObject(process.hProcess, static_cast<DWORD>(std::chrono::milliseconds{deadline}.count())),
              WAIT_OBJECT_0);
    DWORD exit_code = EXIT_FAILURE;
    THROW_IF_WIN32_BOOL_FALSE(GetExitCodeProcess(process.hProcess, &exit_code));
    EXPECT_EQ(exit_code, static_cast<DWORD>(EXIT_SUCCESS));
}

TEST(gui_program, starts_with_per_monitor_scaling_and_closes_with_exit_code_zero)
{
    run_program([](HWND window) {
        EXPECT_TRUE(AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(window),
                                                 DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2));
    });
}

// Polls because no test code runs in the program.
static void wait_for_rows(HWND table)
{
    const auto end = std::chrono::steady_clock::now() + deadline;
    while (SendMessageW(table, LVM_GETITEMCOUNT, 0, 0) == 0)
    {
        ASSERT_LT(std::chrono::steady_clock::now(), end);
        Sleep(1);
    }
}

TEST(gui_program, announces_the_number_of_matches_and_closes_while_a_screen_reader_listens)
{
    const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
    announcements heard;
    wil::com_ptr<IUIAutomation5> automation;
    run_program([&heard, &automation](HWND window) {
        wait_for_rows(child(window, WC_LISTVIEWW));
        automation = listen_to_notifications(window, heard);
        // No file name can contain this character.
        PostMessageW(filter_box(window), WM_CHAR, '?', 0);
        ASSERT_TRUE(is_signalled(heard.arrived));
        EXPECT_TRUE(heard.texts.front().starts_with(L"0 of "));
    });
}
