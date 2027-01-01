#include "main_window.h"
#include "main_window_test_support.h"
#include "scripted_monitoring.h"
#include "stepped_engine.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>

#include <CommCtrl.h>
#include <bit>
#include <cstdlib>
#include <initializer_list>
#include <utility>
#include <wil/resource.h>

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

static void copy_on_own_window_station()
{
    hold_key(VK_CONTROL);
    run_on_own_window_station(two_processes(), copy_with_shortcut);
}

TEST(main_window, copies_the_selected_row_with_ctrl_c_unless_the_clipboard_is_blocked)
{
    EXPECT_EXIT(exit_after(copy_on_own_window_station), testing::ExitedWithCode(EXIT_SUCCESS), "");
}
