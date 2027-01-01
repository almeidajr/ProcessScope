#include "collection.h"
#include "main_window.h"
#include "main_window_test_support.h"
#include "scripted_monitoring.h"
#include "stepped_engine.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>
#include <objbase.h>

#include <CommCtrl.h>
#include <UIAutomationClient.h>
#include <UIAutomationCore.h>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <print>
#include <string>
#include <utility>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>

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

static void change_row_count_with_focus()
{
    clear_key_state();
    run_with_focus(vector_of<collection_result>(
                       {snapshot_of({process(1, "a", 0), process(2, "b", 0), process(3, "c", 0)}),
                        snapshot_of({process(1, "a", 0), process(2, "b", 0), process(3, "c", 0), process(4, "d", 0)})}),
                   change_row_count);
}

TEST(main_window, raises_no_focus_event_when_processes_join_or_leave)
{
    // In its own process, because the window class loses its icon when another desktop closes.
    EXPECT_EXIT(exit_after(change_row_count_with_focus), testing::ExitedWithCode(EXIT_SUCCESS), "");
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
    EXPECT_GT(window_text(child(window, STATUSCLASSNAMEW)).size(), 127U);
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
