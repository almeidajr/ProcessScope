#include "main_window.h"
#include "main_window_test_support.h"
#include "stepped_engine.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>
#include <combaseapi.h>
#include <objbase.h>

#include <CommCtrl.h>
#include <UIAutomationClient.h>
#include <UIAutomationCore.h>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <semaphore>
#include <tuple>
#include <utility>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wil/win32_helpers.h>

using namespace std::chrono_literals;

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
    EXPECT_EQ(window_text(interval_button(window)), L"&Interval: 5 seconds  \u{25be}");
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
    EXPECT_EQ(window_text(box), L"a");
}

static void move_focus_and_press_on_own_desktop()
{
    run_sessions_on_own_desktop(2, move_focus_and_press);
}

TEST(main_window, moves_through_the_command_bar_and_the_table_with_tab)
{
    EXPECT_EXIT(exit_after(move_focus_and_press_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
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
    EXPECT_EQ(window_text(window), L"Paused - ProcessScope");
    EXPECT_EQ(window_text(child(window, STATUSCLASSNAMEW)), L"Paused");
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
