#pragma once

#include "collection.h"
#include "main_window.h"
#include "monitoring.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include "stepped_engine.h"
#include "system_theme.h"
#include "window_messages.h"
#include "window_style.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>

#include <UIAutomationClient.h>
#include <UIAutomationCore.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <format>
#include <initializer_list>
#include <optional>
#include <print>
#include <ranges>
#include <semaphore>
#include <string>
#include <string_view>
#include <strsafe.h>
#include <thread>
#include <utility>
#include <vector>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wil/win32_helpers.h>
#include <wrl/implements.h>
#include <wtypes.h>

// The window itself uses WM_APP.
inline constexpr UINT test_message = WM_APP + 1;

inline constexpr UINT heard_event_message = WM_APP + 3;

inline constexpr UINT hold_message = WM_APP + 4;

auto process(std::uint32_t pid, std::string name, std::int64_t used_ticks) -> process_row;

auto snapshot_of(std::initializer_list<process_row> rows) -> collected_snapshot;

auto quiet_api() -> monitoring_api;

auto fixed_settings() -> settings_reader;

// Real mouse input goes to whatever lies below, and Windows does not activate the window when another one closes. So
// only simulated input reaches the window.
void ignore_real_input(HWND window);

// Runs the window on this thread, as the program does, while the action uses it from another one. Then closes it.
void run_with(main_window& window, const auto& action)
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

// The points are relative to the window.
auto pixels_of(HWND window, const std::vector<POINT>& points) -> std::vector<COLORREF>;

auto center_pixel(HWND window) -> COLORREF;

// Needs COM on the calling thread, which must not be the window's.
auto element_of(HWND window) -> wil::com_ptr_t<IUIAutomationElement>;

auto accessible_name(HWND window) -> wil::unique_bstr;

auto child(HWND window, const wchar_t* type) -> HWND;

auto pause_button(HWND window) -> HWND;

auto interval_button(HWND window) -> HWND;

auto filter_box(HWND window) -> HWND;

inline constexpr std::size_t longest_text = 300;

auto control_text(HWND window) -> std::wstring;

auto cell(HWND table, std::pair<int, int> row_and_column) -> std::wstring;

inline constexpr auto columns = std::views::iota(0, 5);

auto cells(HWND table) -> std::vector<std::vector<std::wstring>>;

auto row_of(std::initializer_list<std::wstring> texts) -> std::vector<std::wstring>;

// Still answers messages that other threads send, as a busy window does now and then.
auto is_signalled_while_answering(std::counting_semaphore<>& signal) -> bool;

// Counts how often the table draws each of its first rows.
void count_draw(std::array<int, 4>& draws, LPARAM lparam);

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

void change_appearance(stepped_window& target, const windows_appearance& changed);

// Simulates a computer with the dark theme.
void set_mode(stepped_window& target, color_mode mode);

void set_colors(stepped_window& target, bool is_dark);

// The window handles its posted messages in order, so it has shown each earlier update when it handles this one.
void wait_until_shown(stepped_window& target);

auto control_area(HWND window) -> RECT;

auto height_of(HWND window) -> LONG;

void change_display_scale(HWND window, WORD dpi, RECT suggested);

inline constexpr WORD double_dpi = 192;

// Fits on the small display of a build server.
inline constexpr RECT suggested_area{.left = 40, .top = 40, .right = 940, .bottom = 740};

// Null while the message bar is hidden.
auto message_bar(HWND window) -> HWND;

auto failed() -> collection_result;

void run_after(std::initializer_list<collection_result> results, const auto& action)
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

void resize(HWND window, SIZE size);

auto row_area(HWND table, int row) -> RECT;

auto many_processes() -> collected_snapshot;

inline constexpr std::size_t key_count = 256;

// The list and the shortcuts read Ctrl and Shift from here.
void clear_key_state();

void hold_key(std::size_t key);

auto key_state() -> std::array<BYTE, key_count>;

// The selected and the focused row, or -1.
auto position(HWND table) -> std::pair<int, int>;

void select(HWND table, int row);

// The red parts of the darkest and the lightest pixel. Smoothing brings the edges of text closer to the background.
auto reds_in(HWND window, const RECT& area) -> std::pair<int, int>;

// The theme of Windows colors the hint, and the window colors the text.
void expect_readable_filter_box(HWND window, bool is_dark);

auto pids(HWND table) -> std::vector<std::wstring>;

// The arrow of each column: 1 for ascending, -1 for descending and 0 for none.
auto sort_arrows(HWND table) -> std::vector<int>;

void click_first_header(HWND table);

auto is_order_held(HWND window) -> bool;

// The PIDs, and whether the status line counts one more process.
auto shown_and_waiting(HWND window) -> std::pair<std::vector<std::wstring>, bool>;

using pids_and_position = std::pair<std::vector<std::wstring>, std::pair<int, int>>;

auto type_in_box(stepped_window& target, std::initializer_list<int> characters) -> pids_and_position;

void CALLBACK report_event(HWINEVENTHOOK /*hook*/, DWORD /*event*/, HWND window, LONG /*object*/, LONG /*child*/,
                           DWORD /*thread*/, DWORD /*time*/);

struct own_desktop
{
    std::array<BYTE, key_count> keys;
    wil::unique_hdesk handle;
};

// Makes a desktop of its own the thread's, so that taking the focus does not disturb the user.
auto use_own_desktop() -> own_desktop;

void run_on_own_desktop(stepped_window& target, const own_desktop& desktop, const auto& action)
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
void run_with_events(std::pair<DWORD, DWORD> kinds, std::vector<collection_result> results, const auto& action)
{
    const auto desktop = use_own_desktop();
    stepped_window target{.engine = {.results = std::move(results)}};
    const wil::unique_hwineventhook hook{SetWinEventHook(kinds.first, kinds.second, wil::GetModuleInstanceHandle(),
                                                         &report_event, GetCurrentProcessId(), GetCurrentThreadId(),
                                                         WINEVENT_INCONTEXT)};
    ASSERT_TRUE(hook);
    run_on_own_desktop(target, desktop, action);
}

void run_with_focus(std::vector<collection_result> results, const auto& action)
{
    run_with_events({EVENT_OBJECT_FOCUS, EVENT_OBJECT_SELECTIONWITHIN}, std::move(results), action);
}

[[noreturn]] void exit_after(const auto& test)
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

void show_next(stepped_window& target);

auto incomplete(std::initializer_list<process_row> rows) -> collected_snapshot;

void choose_current_interval(HWND window);

auto focus_of(HWND window) -> HWND;

// Uses the control with the focus.
void press(stepped_window& target, WPARAM key, bool is_alt_down);

auto is_paused(HWND window) -> bool;

// Null for a menu window that Windows keeps for later.
auto menu_in(HWND menu_window) -> HMENU;

// Null if no menu is open.
auto menu_window(HWND window) -> HWND;

// Each text, with "* " before an item with a bullet and "- " before a disabled one.
auto menu_items(HMENU menu) -> std::vector<std::wstring>;

void expect_first_observation(stepped_window& target);

void expect_interval(stepped_window& target, std::chrono::milliseconds interval);

// Each session gets two observations of one process.
void run_sessions_on_own_desktop(std::size_t sessions, const auto& action)
{
    clear_key_state();
    const auto desktop = use_own_desktop();
    std::vector<collection_result> results;
    results.assign(sessions * 2, snapshot_of({process(1, "a", 0)}));
    stepped_window target{.engine = {.results = std::move(results)}};
    run_on_own_desktop(target, desktop, action);
}

// Does the same as a press, without the focus.
void click(HWND button);

void expect_open_menu(stepped_window& target, bool is_open);

struct shown_message
{
    std::wstring_view title;
    COLORREF background;
    COLORREF dark_background;
    std::wstring_view start;
    std::wstring_view end;
    bool is_new = true;
};

// Nothing else tells when the worker has handed over an error.
void wait_until_stopped(stepped_window& target);

// Without a further result, the engine throws.
void stop_by_error(stepped_window& target);

auto stopped_message() -> shown_message;

void expect_bar_colors(stepped_window& target, HWND window, const shown_message& expected);

void expect_message(stepped_window& target, HWND window, const shown_message& expected);

struct announcements
{
    std::vector<std::wstring> texts;
    std::counting_semaphore<> arrived{0};
};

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

// Needs COM on the calling thread. Hears the notifications of the window until the result is gone.
auto listen_to_notifications(HWND window, announcements& heard) -> wil::com_ptr_t<IUIAutomation5>;
