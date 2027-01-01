#include "collection.h"
#include "main_window.h"
#include "main_window_test_support.h"
#include "scripted_monitoring.h"
#include "stepped_engine.h"
#include "window_messages.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>
#include <objbase.h>

#include <CommCtrl.h>
#include <UIAutomationClient.h>
#include <UIAutomationCore.h>
#include <bit>
#include <cstdlib>
#include <initializer_list>
#include <ranges>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>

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
    EXPECT_TRUE(window_text(child(window, STATUSCLASSNAMEW)).starts_with(L"Processes: 1 of 3  "));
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
        EXPECT_EQ((filter_state{focus_of(window), window_text(box), pids(table)}), expected);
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
    EXPECT_EQ(window_text(box), L"b");
    EXPECT_EQ(pids(table), row_of({L"2"}));
    PostMessageW(box, WM_KEYDOWN, 'Z', 0);
    wait_until_shown(target);
    wait_until_shown(target);
    EXPECT_EQ(window_text(box), L"");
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
    EXPECT_EQ(window_text(box), L"text");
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
    EXPECT_TRUE(window_text(child(window, STATUSCLASSNAMEW)).starts_with(L"Processes: 2 of 4  "));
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
