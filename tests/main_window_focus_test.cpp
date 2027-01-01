#include "collection.h"
#include "main_window.h"
#include "main_window_test_support.h"
#include "scripted_monitoring.h"
#include "stepped_engine.h"
#include "window_messages.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>
#include <combaseapi.h>
#include <objbase.h>

#include <CommCtrl.h>
#include <UIAutomationClient.h>
#include <UIAutomationCore.h>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <initializer_list>
#include <ranges>
#include <semaphore>
#include <string>
#include <string_view>
#include <strsafe.h>
#include <tuple>
#include <utility>
#include <vector>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wil/win32_helpers.h>

using namespace std::chrono_literals;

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

TEST(main_window, starts_on_its_own_desktop_with_only_the_requested_keys_down)
{
    EXPECT_EXIT(exit_after(start_with_stuck_button), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

TEST(main_window, raises_no_focus_event_when_processes_join_or_leave)
{
    // In its own process, because the window class loses its icon when another desktop closes.
    EXPECT_EXIT(exit_after(change_row_count_with_focus), testing::ExitedWithCode(EXIT_SUCCESS), "");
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
    EXPECT_GT(control_text(child(window, STATUSCLASSNAMEW)).size(), 127U);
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

static void choose_interval(stepped_window& target, WPARAM key)
{
    press(target, 'I', true);
    EXPECT_NE(menu_window(target.window.handle()), nullptr);
    press(target, key, false);
    EXPECT_EQ(menu_window(target.window.handle()), nullptr);
}

static void choose_interval_while_paused(stepped_window& target, HWND window)
{
    press(target, 'P', true);
    EXPECT_TRUE(is_paused(window));
    EXPECT_EQ(cell(child(window, WC_LISTVIEWW), {0, 2}), L"0.0%");
    choose_interval(target, '5');
    EXPECT_TRUE(is_paused(window));
    EXPECT_EQ(control_text(interval_button(window)), L"&Interval: 5 seconds  \u{25be}");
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

static void use_access_keys_on_own_desktop()
{
    constexpr std::size_t sessions = 5;
    run_sessions_on_own_desktop(sessions, use_access_keys);
}

TEST(main_window, pauses_resumes_and_chooses_the_interval_with_access_keys)
{
    EXPECT_EXIT(exit_after(use_access_keys_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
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
    EXPECT_EQ(control_text(box), L"a");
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
        EXPECT_EQ((filter_state{focus_of(window), control_text(box), pids(table)}), expected);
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
