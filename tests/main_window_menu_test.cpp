#include "collection.h"
#include "main_window.h"
#include "main_window_test_support.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include "stepped_engine.h"
#include "window_messages.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>

#include <CommCtrl.h>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <optional>
#include <ranges>
#include <semaphore>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <wil/resource.h>
#include <wil/result_macros.h>

using namespace std::chrono_literals;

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
    EXPECT_EQ(control_text(window), L"Paused - ProcessScope");
    EXPECT_EQ(control_text(child(window, STATUSCLASSNAMEW)), L"Paused");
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
    EXPECT_EQ(control_text(box), L"b");
    EXPECT_EQ(pids(table), row_of({L"2"}));
    PostMessageW(box, WM_KEYDOWN, 'Z', 0);
    wait_until_shown(target);
    wait_until_shown(target);
    EXPECT_EQ(control_text(box), L"");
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
    EXPECT_EQ(control_text(box), L"text");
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
