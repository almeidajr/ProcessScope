#include "main_window_test_support.h"
#include "stepped_engine.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>
#include <objbase.h>

#include <CommCtrl.h>
#include <UIAutomationClient.h>
#include <chrono>
#include <cstdlib>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wil/windowing.h>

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
