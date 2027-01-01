#include "collection.h"
#include "main_window_test_support.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include "stepped_engine.h"
#include "window_messages.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>
#include <objbase.h>

#include <CommCtrl.h>
#include <UIAutomationClient.h>
#include <UIAutomationCore.h>
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <initializer_list>
#include <iterator>
#include <ranges>
#include <semaphore>
#include <string>
#include <string_view>
#include <strsafe.h>
#include <utility>
#include <vector>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <wtypesbase.h>

using namespace std::chrono_literals;

namespace
{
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

TEST(main_window, shows_each_message_in_the_bar_and_the_title)
{
    run_with_messages([](stepped_window& target, HWND window) {
        expect_message(target, window, message_steps().front().expected);
        step_through_messages(target, window, expect_message);
        // Pausing removes a recovery message.
        click(pause_button(window));
        EXPECT_EQ(message_bar(window), nullptr);
        EXPECT_EQ(control_area(child(window, WC_LISTVIEWW)).bottom, control_area(child(window, STATUSCLASSNAMEW)).top);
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
                expected_texts.push_back(control_text(message_bar(shown)));
            }
        });
    stop_by_error(target);
    EXPECT_TRUE(is_signalled(heard.arrived));
    expected_texts.push_back(control_text(message_bar(window)));
    LiveSetting setting = Off;
    THROW_IF_FAILED(element_of(message_bar(window)).query<IUIAutomationElement2>()->get_CurrentLiveSetting(&setting));
    EXPECT_EQ(setting, Polite);
    THROW_IF_FAILED(automation->RemoveAllEventHandlers());
    EXPECT_EQ(heard.texts, expected_texts);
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
    EXPECT_TRUE(control_text(child(window, STATUSCLASSNAMEW)).starts_with(L"Processes: 2 of 4  "));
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
