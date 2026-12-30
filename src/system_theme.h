#pragma once
#include <Windows.h>
#include <memory>

// Posted to the window when the Windows text size changes, with the new percentage as WPARAM. Dialog functions
// use the first WM_USER numbers.
inline constexpr UINT text_size_changed = WM_USER + 101;

// Narrator does not set this flag.
auto is_screen_reader_flag_set() -> bool;

// Reads the Windows settings, and reports their changes to the window until it is destroyed.
class system_theme
{
  public:
    explicit system_theme(HWND window);
    system_theme(const system_theme&) = delete;
    system_theme(system_theme&&) = delete;
    auto operator=(const system_theme&) -> system_theme& = delete;
    auto operator=(system_theme&&) -> system_theme& = delete;
    ~system_theme();

    [[nodiscard]] auto text_percent() const -> unsigned;

  private:
    // Keeps C++/WinRT out of this header.
    class listener;
    std::unique_ptr<listener> settings;
};
