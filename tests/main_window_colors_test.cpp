#include "collection.h"
#include "main_window.h"
#include "main_window_test_support.h"
#include "scripted_monitoring.h"
#include "stepped_engine.h"
#include "system_theme.h"
#include "window_messages.h"
#include "window_style.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>

#include <CommCtrl.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdlib>
#include <dwmapi.h>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <strsafe.h>
#include <utility>
#include <vector>
#include <wil/resource.h>
#include <wil/result_macros.h>

using namespace std::chrono_literals;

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
    const auto whole = control_area(window);
    auto* const table = child(window, WC_LISTVIEWW);
    const auto button = control_area(pause_button(window));
    const auto list = control_area(table);
    const auto header = control_area(child(table, WC_HEADERW));
    const auto status_line = control_area(child(window, STATUSCLASSNAMEW));
    const auto box = control_area(filter_box(window));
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
