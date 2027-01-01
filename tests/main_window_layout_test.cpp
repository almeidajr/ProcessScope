#include "collection.h"
#include "main_window.h"
#include "main_window_test_support.h"
#include "monitoring_view.h"
#include "scripted_monitoring.h"
#include "stepped_engine.h"
#include "system_theme.h"
#include "window_messages.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>

#include <CommCtrl.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <optional>
#include <ranges>
#include <semaphore>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>
#include <wil/resource.h>
#include <wil/result_macros.h>

using namespace std::chrono_literals;

static void set_text_size(stepped_window& target, unsigned percent)
{
    windows_appearance changed = target.appearance;
    changed.text_percent = percent;
    change_appearance(target, changed);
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

static constexpr WORD medium_dpi = 144;

static constexpr unsigned normal_text = 100;

static constexpr unsigned large_text = 150;

static constexpr unsigned largest_text = 225;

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
        expect_area(control_area(handle), suggested_area);
    });
}

TEST(main_window, follows_the_text_size)
{
    stepped_window target{.engine = {.results = vector_of<collection_result>({snapshot_of({})})}};
    run_with(target.window, [&target](HWND handle) {
        change_display_scale(handle, USER_DEFAULT_SCREEN_DPI, suggested_area);
        set_text_size(target, large_text);
        expect_area(control_area(handle), suggested_area);
        set_text_size(target, largest_text);
        EXPECT_EQ(cell_style(handle), expected_style(32, {900, 216, 180, 315, 315}));
        // The command bar no longer fits.
        EXPECT_GT(control_area(handle).right, suggested_area.right);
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
        const auto area = control_area(control);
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
    const auto place = control_area(control);
    const auto window = control_area(GetParent(control));
    EXPECT_GT(place.left, window.left);
    EXPECT_LT(place.right, window.right);
}

static void expect_to_fit(HWND button)
{
    SIZE text{};
    // Asks for the width too.
    text.cx = 0;
    EXPECT_EQ(SendMessageW(button, BCM_GETIDEALSIZE, 0, std::bit_cast<LPARAM>(&text)), TRUE);
    const auto place = control_area(button);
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
        EXPECT_EQ(control_text(message_bar(handle)), L"Monitoring has recovered.");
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
    const auto bar = control_area(message_bar(window));
    const auto table = control_area(child(window, WC_LISTVIEWW));
    const auto status_line = control_area(child(window, STATUSCLASSNAMEW));
    expect_area(bar, {.left = table.left, .top = table.bottom, .right = table.right, .bottom = status_line.top});
    EXPECT_EQ(bar.bottom - bar.top, height);
}

// At 100%.
static constexpr LONG one_line_bar_height = 44;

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
        const auto area = control_area(handle);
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
        const auto area = control_area(handle);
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
        auto area = control_area(control);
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
        const auto table = control_area(child(handle, WC_LISTVIEWW));
        const auto status_line = control_area(child(handle, STATUSCLASSNAMEW));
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
