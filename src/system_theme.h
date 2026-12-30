#pragma once
#include <Windows.h>
#include <memory>

// Posted to the window when the Windows text size changes, with the new percentage as WPARAM. Dialog functions
// use the first WM_USER numbers.
inline constexpr UINT text_size_changed = WM_USER + 101;

// Posted to the window when the Windows colors change. WPARAM: whether they are dark. LPARAM: has_dark_theme().
inline constexpr UINT colors_changed = WM_USER + 104;

// Narrator does not set this flag.
auto is_screen_reader_flag_set() -> bool;

// Whether Windows has the undocumented theme for the bars of a dark window.
auto has_dark_theme() -> bool;

// For the table with its scroll bars, and for buttons.
void set_control_theme(HWND control, bool is_dark);

// For the header of the table and the status line. The dark one leaves the text of the header black.
void set_bar_theme(HWND bar, bool is_dark);

// For all popup menus of the program. They stay light if Windows lacks one of the undocumented functions.
void set_menu_theme(bool is_dark);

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
    [[nodiscard]] auto is_dark() const -> bool;

  private:
    // Keeps C++/WinRT out of this header.
    class listener;
    std::unique_ptr<listener> settings;
};
