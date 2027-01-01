#include "collection.h"
#include "main_window.h"
#include "main_window_test_support.h"
#include "monitoring_view.h"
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
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <optional>
#include <print>
#include <ranges>
#include <semaphore>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <strsafe.h>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wil/windowing.h>

using namespace std::chrono_literals;

// For the log of a build server, whose desktop decides whether the window tests can work.
static void print_desktop(HWND window)
{
    USEROBJECTFLAGS flags{};
    THROW_IF_WIN32_BOOL_FALSE(
        GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &flags, sizeof(flags), nullptr));
    std::println("window station visible: {}, window visible: {}, dpi: {}, displays: {}",
                 (flags.dwFlags & WSF_VISIBLE) != 0, IsWindowVisible(window) != FALSE, GetDpiForWindow(window),
                 GetSystemMetrics(SM_CMONITORS));
}

TEST(main_window, paints_when_shown_without_activation)
{
    std::counting_semaphore<> painted{0};
    main_window window{quiet_api(),
                       [&painted](UINT message, WPARAM, LPARAM lparam) -> std::optional<LRESULT> {
                           // The list sends this only while it paints.
                           if (message == WM_NOTIFY && std::bit_cast<const NMHDR*>(lparam)->code == NM_CUSTOMDRAW)
                           {
                               painted.release(1);
                           }
                           return std::nullopt;
                       },
                       fixed_settings()};
    run_with(window, [&painted](HWND handle) {
        ASSERT_TRUE(painted.try_acquire_for(deadline));
        print_desktop(handle);
        const auto pixel = center_pixel(handle);
        std::println("Painted, client pixel: {:#08x}", pixel);
        EXPECT_EQ(pixel, GetSysColor(COLOR_WINDOW));
    });
}

// A point beside the activity line, at the same place in every size of the icon.
static auto tile_color(HICON icon) -> COLORREF
{
    ICONINFO parts{};
    THROW_IF_WIN32_BOOL_FALSE(GetIconInfo(icon, &parts));
    const wil::unique_hbitmap mask{parts.hbmMask};
    const wil::unique_hbitmap color{parts.hbmColor};
    const wil::unique_hdc memory{CreateCompatibleDC(nullptr)};
    const auto selected = wil::SelectObject(memory.get(), color.get());
    // The hot spot of an icon is its center.
    return GetPixel(memory.get(), static_cast<int>(parts.xHotspot * 3 / 2), static_cast<int>(parts.yHotspot / 2));
}

TEST(main_window, shows_the_icon_of_the_program)
{
    main_window window{quiet_api(), {}, fixed_settings()};
    run_with(window, [](HWND handle) {
        constexpr COLORREF tile_blue = 0xD06F1F;
        for (const auto size : {GCLP_HICON, GCLP_HICONSM})
        {
            auto* const icon = std::bit_cast<HICON>(GetClassLongPtrW(handle, size));
            ASSERT_NE(icon, nullptr);
            EXPECT_EQ(tile_color(icon), tile_blue);
        }
    });
}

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

template <typename exception> static auto failure_text(bool has_started, const auto& action) -> std::wstring
{
    try
    {
        action();
    }
    catch (const exception&)
    {
        return describe_failure(std::current_exception(), has_started);
    }
    return L"no failure";
}

// In the language of Windows.
static auto windows_error_text(int error) -> std::wstring
{
    return std::filesystem::path{std::system_category().message(error), std::filesystem::path::auto_format}.wstring();
}

TEST(main_window, closes_after_a_failure_and_reports_the_first_one)
{
    int handled = 0;
    const main_window* target = nullptr;
    main_window window{quiet_api(),
                       [&handled, &target](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
                           if (message == test_message)
                           {
                               ++handled;
                               SendMessageW(target->handle(), test_message + 1, 0, 0);
                               THROW_WIN32(ERROR_INVALID_DATA);
                           }
                           if (message == test_message + 1)
                           {
                               THROW_WIN32(ERROR_ACCESS_DENIED);
                           }
                           return std::nullopt;
                       },
                       fixed_settings()};
    target = &window;
    PostMessageW(window.handle(), test_message, 0, 0);
    PostMessageW(window.handle(), test_message, 0, 0);
    EXPECT_EQ(failure_text<wil::ResultException>(true, [&window] { window.run(SW_SHOWNOACTIVATE); }),
              std::format(L"ProcessScope has to close because of an error.\n\nCause: {}\nError code: 0x80070005",
                          windows_error_text(ERROR_ACCESS_DENIED)));
    EXPECT_EQ(window.handle(), nullptr);
    EXPECT_EQ(handled, 1);
}

TEST(main_window, reports_a_failure_to_start_without_a_pending_quit)
{
    EXPECT_EQ(failure_text<std::system_error>(false,
                                              [] {
                                                  const main_window window{
                                                      quiet_api(),
                                                      [](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
                                                          if (message == WM_CREATE)
                                                          {
                                                              throw std::system_error{ERROR_NOT_ENOUGH_MEMORY,
                                                                                      std::system_category()};
                                                          }
                                                          return std::nullopt;
                                                      },
                                                      fixed_settings()};
                                              }),
              std::format(L"ProcessScope could not start.\n\nCause: {}\nError code: 0x80070008",
                          windows_error_text(ERROR_NOT_ENOUGH_MEMORY)));
    MSG quit{};
    EXPECT_EQ(PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE), FALSE);
}

TEST(main_window, describes_a_failure_with_the_accented_text_of_the_exception)
{
    EXPECT_EQ(
        failure_text<std::invalid_argument>(
            true, [] { throw std::invalid_argument{std::filesystem::path{std::wstring{L"A\u{e7}\u{e3}o"}}.string()}; }),
        L"ProcessScope has to close because of an error.\n\nCause: A\u{e7}\u{e3}o\nError code: 0x80070057");
}

static void choose_interval_while_stopped(stepped_window& target, HWND window)
{
    expect_message(target, window, stopped_message());
    EXPECT_EQ(control_text(pause_button(window)), L"&Resume");
    EXPECT_EQ(cell(child(window, WC_LISTVIEWW), {0, 2}), L"0.0%");
    const auto captures = target.engine.captures;
    SendMessageW(window, WM_COMMAND, first_interval_command + interval_choices.size() - 1, 0);
    EXPECT_EQ(control_text(interval_button(window)), L"&Interval: 5 seconds  \u{25be}");
    expect_message(target, window, stopped_message());
    EXPECT_EQ(target.engine.captures, captures);
}

static void resume_after_an_error(stepped_window& target, HWND window)
{
    expect_first_observation(target);
    expect_interval(target, 1s);
    stop_by_error(target);
    choose_interval_while_stopped(target, window);
    // The new session gets the same results again.
    target.engine.captures = 0;
    click(pause_button(window));
    EXPECT_EQ(message_bar(window), nullptr);
    EXPECT_FALSE(is_paused(window));
    expect_first_observation(target);
    constexpr auto chosen = 5s;
    expect_interval(target, chosen);
    EXPECT_EQ(message_bar(window), nullptr);
}

TEST(main_window, resumes_after_an_engine_error)
{
    const collection_result result = snapshot_of({process(1, "a", 0)});
    stepped_window target{.engine = {.results = vector_of({result, result})}};
    run_with(target.window, [&target](HWND window) { resume_after_an_error(target, window); });
}

TEST(main_window, shows_an_accented_engine_error_unchanged)
{
    static constexpr auto cause = L"Mem\u{f3}ria insuficiente. A\u{e7}\u{e3}o n\u{e3}o conclu\u{ed}da.";
    const auto capture = [] -> collection_result {
        // In the code page of the process, like the texts from Windows in exceptions.
        throw std::invalid_argument{std::filesystem::path{std::wstring{cause}}.string()};
    };
    stepped_window target{.engine = {}, .api = {.capture = capture}};
    run_with(target.window, [&target](HWND window) {
        wait_until_stopped(target);
        EXPECT_EQ(control_text(message_bar(window)),
                  std::wstring{L"Monitoring has stopped because of an error. Resume to try again. Cause: "} + cause);
    });
}

TEST(main_window, closes_with_a_wake_up_and_changed_settings_still_queued)
{
    stepped_engine engine{.results = vector_of<collection_result>({snapshot_of({})})};
    main_window window{stepped_api(engine), {}, fixed_settings()};
    ASSERT_TRUE(is_signalled(engine.idle));
    PostMessageW(window.handle(), settings_changed, 0, 0);
    SendMessageW(window.handle(), WM_CLOSE, 0, 0);
    window.run(SW_SHOWNOACTIVATE);
    EXPECT_EQ(window.handle(), nullptr);
}

static void close_with_open_menu()
{
    clear_key_state();
    const auto desktop = use_own_desktop();
    // The message bar is one of the controls that no longer exist when the menu returns.
    stepped_window target{.engine = {.results = vector_of<collection_result>({incomplete({process(1, "a", 0)})})}};
    run_on_own_desktop(target, desktop, [](stepped_window& shown, HWND window) {
        ASSERT_TRUE(is_signalled(shown.engine.idle));
        wait_until_shown(shown);
        PostMessageW(window, WM_CONTEXTMENU, std::bit_cast<WPARAM>(child(window, WC_LISTVIEWW)), -1);
        expect_open_menu(shown, true);
    });
}

TEST(main_window, closes_without_an_error_while_the_table_menu_is_open)
{
    EXPECT_EXIT(exit_after(close_with_open_menu), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

TEST(main_window, closes_while_observations_keep_arriving)
{
    std::counting_semaphore<> captured{0};
    std::atomic<std::chrono::steady_clock::time_point> now;
    const auto capture = [&captured] {
        captured.release(1);
        return snapshot_of({process(1, "a", 0)});
    };
    const auto wait = [&now](const std::stop_token& /*stop*/, std::chrono::steady_clock::time_point time) {
        now = time;
    };
    const auto read = [&now] -> std::chrono::steady_clock::time_point { return now; };
    main_window window{{.capture = capture, .clock = {.now = read, .wait = wait}}, {}, fixed_settings()};
    run_with(window, [&captured](HWND /*handle*/) {
        constexpr int enough = 1'000;
        for ([[maybe_unused]] const int count : std::views::iota(0, enough))
        {
            ASSERT_TRUE(is_signalled(captured));
        }
    });
}

TEST(main_window, waits_for_a_running_capture_after_closing)
{
    std::counting_semaphore<> started{0};
    std::counting_semaphore<> closing{0};
    std::atomic has_returned = false;
    const auto capture = [&started, &closing, &has_returned] {
        started.release(1);
        EXPECT_TRUE(is_signalled(closing));
        has_returned = true;
        return snapshot_of({});
    };
    main_window window{{.capture = capture},
                       [&closing](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
                           if (message == WM_CLOSE)
                           {
                               closing.release(1);
                           }
                           return std::nullopt;
                       },
                       fixed_settings()};
    run_with(window, [&started](HWND /*window*/) { ASSERT_TRUE(is_signalled(started)); });
    EXPECT_TRUE(has_returned);
}

// The message queue is full, so not even the worker's last message arrives.
static void run_with_full_queue()
{
    std::counting_semaphore<> never{0};
    const auto capture = [thread = GetCurrentThreadId()] -> collection_result {
        while (PostThreadMessageW(thread, WM_NULL, 0, 0) != FALSE)
        {
            // Until the queue is full.
        }
        THROW_WIN32(ERROR_ACCESS_DENIED);
    };
    const main_window window{{.capture = capture}, {}, fixed_settings()};
    std::ignore = is_signalled(never);
}

TEST(main_window, ends_the_program_when_the_last_wake_up_cannot_be_posted)
{
    EXPECT_DEATH(run_with_full_queue(), "");
}

static auto visible_window(DWORD thread) -> HWND
{
    HWND found = nullptr;
    wil::for_each_thread_window(thread, [&found](HWND window) {
        if (IsWindowVisible(window) != FALSE)
        {
            found = window;
        }
    });
    return found;
}

// Polls because Windows does not announce the first window of another process. Null when the process ends or is late.
static auto wait_for_window(const PROCESS_INFORMATION& process) -> HWND
{
    constexpr DWORD poll_milliseconds = 10;
    constexpr int attempts = 1'000;
    for (int attempt = 0; attempt < attempts; ++attempt)
    {
        if (auto* const window = visible_window(process.dwThreadId))
        {
            return window;
        }
        if (WaitForSingleObject(process.hProcess, poll_milliseconds) != WAIT_TIMEOUT)
        {
            break;
        }
    }
    return nullptr;
}

static void run_program(const auto& action)
{
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_SHOWNOACTIVATE;
    wil::unique_process_information process;
    THROW_IF_WIN32_BOOL_FALSE(
        CreateProcessW(GUI_PROGRAM, nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process));
    // Does nothing after a normal exit.
    const auto end = wil::scope_exit([&process] { TerminateProcess(process.hProcess, EXIT_FAILURE); });
    auto* const window = wait_for_window(process);
    ASSERT_NE(window, nullptr);
    action(window);
    PostMessageW(window, WM_CLOSE, 0, 0);
    ASSERT_EQ(WaitForSingleObject(process.hProcess, static_cast<DWORD>(std::chrono::milliseconds{deadline}.count())),
              WAIT_OBJECT_0);
    DWORD exit_code = EXIT_FAILURE;
    THROW_IF_WIN32_BOOL_FALSE(GetExitCodeProcess(process.hProcess, &exit_code));
    EXPECT_EQ(exit_code, static_cast<DWORD>(EXIT_SUCCESS));
}

TEST(gui_program, starts_with_per_monitor_scaling_and_closes_with_exit_code_zero)
{
    run_program([](HWND window) {
        EXPECT_TRUE(AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(window),
                                                 DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2));
    });
}

// Polls because no test code runs in the program.
static void wait_for_rows(HWND table)
{
    const auto end = std::chrono::steady_clock::now() + deadline;
    while (SendMessageW(table, LVM_GETITEMCOUNT, 0, 0) == 0)
    {
        ASSERT_LT(std::chrono::steady_clock::now(), end);
        Sleep(1);
    }
}

TEST(gui_program, announces_the_number_of_matches_and_closes_while_a_screen_reader_listens)
{
    const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
    announcements heard;
    wil::com_ptr<IUIAutomation5> automation;
    run_program([&heard, &automation](HWND window) {
        wait_for_rows(child(window, WC_LISTVIEWW));
        automation = listen_to_notifications(window, heard);
        // No file name can contain this character.
        PostMessageW(filter_box(window), WM_CHAR, '?', 0);
        ASSERT_TRUE(is_signalled(heard.arrived));
        EXPECT_TRUE(heard.texts.front().starts_with(L"0 of "));
    });
}
