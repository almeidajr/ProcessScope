#include "main_window.h"
#include <Windows.h>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <format>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <wil/result_macros.h>
#include <wil/win32_helpers.h>

static constexpr auto class_name = L"ProcessScope";

main_window::main_window(message_handler handler) : handler{std::move(handler)}
{
    auto* const instance = wil::GetModuleInstanceHandle();
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = &procedure;
    window_class.hInstance = instance;
    // Windows also takes the small icon from this resource.
    window_class.hIcon = LoadIconW(instance, L"app_icon");
    THROW_LAST_ERROR_IF_NULL(window_class.hIcon);
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    window_class.lpszClassName = class_name;
    THROW_LAST_ERROR_IF(RegisterClassExW(&window_class) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS);
    if (CreateWindowExW(0, class_name, L"ProcessScope", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                        CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, instance, this) == nullptr)
    {
        const auto error = GetLastError();
        // The quit message from WM_DESTROY would close the caller's message box at once.
        MSG quit{};
        PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE);
        if (failure)
        {
            std::rethrow_exception(failure);
        }
        THROW_WIN32(error);
    }
}

main_window::~main_window()
{
    if (window != nullptr)
    {
        DestroyWindow(window);
    }
}

auto main_window::handle() const -> HWND
{
    return window;
}

void main_window::run(int show_command)
{
    ShowWindow(window, show_command);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (failure)
    {
        std::rethrow_exception(failure);
    }
}

auto main_window::procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept -> LRESULT
{
    if (message == WM_NCCREATE)
    {
        auto* const created = static_cast<main_window*>(std::bit_cast<const CREATESTRUCTW*>(lparam)->lpCreateParams);
        created->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, std::bit_cast<LONG_PTR>(created));
    }
    // Null for messages that arrive before WM_NCCREATE.
    auto* const self = std::bit_cast<main_window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    const auto result = self == nullptr ? std::nullopt : self->try_handle(message, wparam, lparam);
    if (message == WM_NCDESTROY && self != nullptr)
    {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->window = nullptr;
    }
    return result ? *result : DefWindowProcW(window, message, wparam, lparam);
}

auto main_window::try_handle(UINT message, WPARAM wparam, LPARAM lparam) noexcept -> std::optional<LRESULT>
try
{
    // After a failure, only the shutdown step still runs.
    return failure && message != WM_DESTROY ? std::nullopt : handle_message(message, wparam, lparam);
}
catch (...)
{
    // A message sent while handling this one can have failed first.
    if (!failure)
    {
        failure = std::current_exception();
    }
    if (message == WM_CREATE)
    {
        return -1;
    }
    // A modal loop can swallow a quit message, but not this one.
    FAIL_FAST_IF_WIN32_BOOL_FALSE(PostMessageW(window, WM_CLOSE, 0, 0));
    return std::nullopt;
}

auto main_window::handle_message(UINT message, WPARAM wparam, LPARAM lparam) const -> std::optional<LRESULT>
{
    if (message == WM_DESTROY)
    {
        PostQuitMessage(EXIT_SUCCESS);
        return 0;
    }
    return handler ? handler(message, wparam, lparam) : std::nullopt;
}

static auto error_code(const std::exception_ptr& failure) noexcept -> HRESULT
{
    try
    {
        std::rethrow_exception(failure);
    }
    catch (const std::system_error& error)
    {
        return HRESULT_FROM_WIN32(static_cast<DWORD>(error.code().value()));
    }
    catch (...)
    {
        return wil::ResultFromCaughtException();
    }
}

auto describe_failure(const std::exception_ptr& failure) -> std::wstring
{
    return std::format(L"ProcessScope has to close because of an error.\n\nError code: {:#010x}",
                       static_cast<std::uint32_t>(error_code(failure)));
}
