#pragma once
#include <Windows.h>
#include <exception>
#include <functional>
#include <optional>
#include <string>

// Returns the result of a message, or nothing for the default handling.
using message_handler = std::function<std::optional<LRESULT>(UINT message, WPARAM wparam, LPARAM lparam)>;

class main_window
{
  public:
    // Creates the window hidden. The handler gets each message except WM_DESTROY.
    // Throws if the window cannot start.
    explicit main_window(message_handler handler);
    main_window(const main_window&) = delete;
    main_window(main_window&&) = delete;
    auto operator=(const main_window&) -> main_window& = delete;
    auto operator=(main_window&&) -> main_window& = delete;
    ~main_window();

    // Null after the window has closed.
    [[nodiscard]] auto handle() const -> HWND;

    // Shows the window and returns after it has closed. Throws the first exception from handling a message, which also
    // closes the window.
    void run(int show_command);

  private:
    static auto CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept -> LRESULT;
    auto try_handle(UINT message, WPARAM wparam, LPARAM lparam) noexcept -> std::optional<LRESULT>;
    [[nodiscard]] auto handle_message(UINT message, WPARAM wparam, LPARAM lparam) const -> std::optional<LRESULT>;

    message_handler handler;
    HWND window = nullptr;
    std::exception_ptr failure;
};

// The text for the message box that reports why the program has to close.
auto describe_failure(const std::exception_ptr& failure) -> std::wstring;
