#include "main_window.h"
#include <gtest/gtest.h>

// UIAutomationClient.h does not include what it needs.
#include <objbase.h>

#include <UIAutomationClient.h>
#include <UIAutomationCore.h>
#include <Windows.h>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <optional>
#include <print>
#include <semaphore>
#include <string>
#include <system_error>
#include <thread>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wil/windowing.h>
#include <wtypesbase.h>

using namespace std::chrono_literals;

static constexpr auto deadline = 10s;

// Runs the window on this thread, as the program does, while the action uses it from another one. Then closes it.
static void run_with(main_window& window, const auto& action)
{
    auto* const handle = window.handle();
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

// Where the window tests can work at all, for the logs of an unknown computer.
static void print_desktop(HWND window)
{
    USEROBJECTFLAGS flags{};
    THROW_IF_WIN32_BOOL_FALSE(
        GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &flags, sizeof(flags), nullptr));
    std::println("window station visible: {}, window visible: {}, dpi: {}, displays: {}",
                 (flags.dwFlags & WSF_VISIBLE) != 0, IsWindowVisible(window) != FALSE, GetDpiForWindow(window),
                 GetSystemMetrics(SM_CMONITORS));
}

static auto center_pixel(HWND window) -> COLORREF
{
    RECT area{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(window, &area));
    const auto width = area.right - area.left;
    const auto height = area.bottom - area.top;
    const auto screen = wil::GetDC(nullptr);
    const wil::unique_hdc memory{CreateCompatibleDC(screen.get())};
    const wil::unique_hbitmap bitmap{CreateCompatibleBitmap(screen.get(), width, height)};
    const auto selected = wil::SelectObject(memory.get(), bitmap.get());
    THROW_IF_WIN32_BOOL_FALSE(PrintWindow(window, memory.get(), 0));
    return GetPixel(memory.get(), width / 2, height / 2);
}

TEST(main_window, paints_when_shown_without_activation)
{
    std::counting_semaphore<> painted{0};
    main_window window{[&painted](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
        if (message == WM_PAINT)
        {
            painted.release(1);
        }
        return std::nullopt;
    }};
    run_with(window, [&painted](HWND handle) {
        ASSERT_TRUE(painted.try_acquire_for(deadline));
        print_desktop(handle);
        const auto pixel = center_pixel(handle);
        std::println("WM_PAINT received, client pixel: {:#08x}", pixel);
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
    constexpr COLORREF tile_blue = 0xD06F1F;
    const main_window window{{}};
    for (const auto size : {GCLP_HICON, GCLP_HICONSM})
    {
        auto* const icon = std::bit_cast<HICON>(GetClassLongPtrW(window.handle(), size));
        ASSERT_NE(icon, nullptr);
        EXPECT_EQ(tile_color(icon), tile_blue);
    }
}

TEST(main_window, has_a_name_and_role_for_screen_readers)
{
    main_window window{{}};
    run_with(window, [](HWND handle) {
        const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
        const auto automation = wil::CoCreateInstance<CUIAutomation8, IUIAutomation>(CLSCTX_INPROC_SERVER);
        wil::com_ptr<IUIAutomationElement> element;
        THROW_IF_FAILED(automation->ElementFromHandle(handle, &element));
        wil::unique_bstr name;
        THROW_IF_FAILED(element->get_CurrentName(&name));
        CONTROLTYPEID role = 0;
        THROW_IF_FAILED(element->get_CurrentControlType(&role));
        std::println("UI Automation name: {}, control type: {}",
                     std::filesystem::path{std::wstring{name.get()}}.string(), role);
        EXPECT_STREQ(name.get(), L"ProcessScope");
        EXPECT_EQ(role, UIA_WindowControlTypeId);
    });
}

template <typename exception> static auto failure_text(const auto& action) -> std::wstring
{
    try
    {
        action();
    }
    catch (const exception&)
    {
        return describe_failure(std::current_exception());
    }
    return L"no failure";
}

TEST(main_window, closes_after_a_failure_and_reports_the_first_one)
{
    int handled = 0;
    const main_window* target = nullptr;
    main_window window{[&handled, &target](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
        if (message == WM_APP)
        {
            ++handled;
            SendMessageW(target->handle(), WM_APP + 1, 0, 0);
            THROW_WIN32(ERROR_INVALID_DATA);
        }
        if (message == WM_APP + 1)
        {
            THROW_WIN32(ERROR_ACCESS_DENIED);
        }
        return std::nullopt;
    }};
    target = &window;
    PostMessageW(window.handle(), WM_APP, 0, 0);
    PostMessageW(window.handle(), WM_APP, 0, 0);
    EXPECT_EQ(failure_text<wil::ResultException>([&window] { window.run(SW_SHOWNOACTIVATE); }),
              L"ProcessScope has to close because of an error.\n\nError code: 0x80070005");
    EXPECT_EQ(window.handle(), nullptr);
    EXPECT_EQ(handled, 1);
}

TEST(main_window, reports_a_failure_to_start_without_a_pending_quit)
{
    EXPECT_EQ(failure_text<std::system_error>([] {
                  const main_window window{[](UINT message, WPARAM, LPARAM) -> std::optional<LRESULT> {
                      if (message == WM_CREATE)
                      {
                          throw std::system_error{ERROR_NOT_ENOUGH_MEMORY, std::system_category()};
                      }
                      return std::nullopt;
                  }};
              }),
              L"ProcessScope has to close because of an error.\n\nError code: 0x80070008");
    MSG quit{};
    EXPECT_EQ(PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE), FALSE);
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

TEST(gui_program, starts_with_per_monitor_scaling_and_closes_with_exit_code_zero)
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
    EXPECT_TRUE(
        AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(window), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2));
    PostMessageW(window, WM_CLOSE, 0, 0);
    ASSERT_EQ(WaitForSingleObject(process.hProcess, static_cast<DWORD>(std::chrono::milliseconds{deadline}.count())),
              WAIT_OBJECT_0);
    DWORD exit_code = EXIT_FAILURE;
    THROW_IF_WIN32_BOOL_FALSE(GetExitCodeProcess(process.hProcess, &exit_code));
    EXPECT_EQ(exit_code, static_cast<DWORD>(EXIT_SUCCESS));
}
