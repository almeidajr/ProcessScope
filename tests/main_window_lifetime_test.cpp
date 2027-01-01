#include "collection.h"
#include "main_window.h"
#include "main_window_test_support.h"
#include "scripted_monitoring.h"
#include "stepped_engine.h"
#include "window_messages.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>

#include <CommCtrl.h>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <ranges>
#include <semaphore>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <system_error>
#include <tuple>
#include <wil/resource.h>
#include <wil/result_macros.h>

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
