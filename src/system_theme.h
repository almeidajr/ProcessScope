#pragma once
#include "window_style.h"
#include <Windows.h>
#include <cstdint>
#include <functional>
#include <memory>

struct windows_appearance
{
    unsigned text_percent = base_text_percent;
    color_mode mode = color_mode::light;
    // Whether Windows has the undocumented theme for the bars of a dark window.
    bool has_dark_theme = false;
};

auto read_appearance() -> windows_appearance;

// PROTOTYPE: 0xRRGGBB, the shade that WinUI uses for an accent fill.
auto accent_color(bool is_dark) -> std::uint32_t;

// Narrator does not set this flag.
auto is_screen_reader_flag_set() -> bool;

// Separate, because the flag is read with each observation, but the appearance only after a change.
struct settings_reader
{
    std::function<windows_appearance()> read_appearance = &::read_appearance;
    std::function<bool()> is_screen_reader_flag_set = &::is_screen_reader_flag_set;
};

// For the table with its scroll bars, and for buttons.
void set_control_theme(HWND control, color_mode mode);

// For the header of the table, the status line and the filter box. The dark one leaves the text of the header black.
void set_bar_theme(HWND bar, bool is_dark);

// For all popup menus of the program. They stay light if Windows lacks one of the undocumented functions.
void set_menu_theme(bool is_dark);

// Posts settings_changed to the window until it is destroyed.
class system_theme
{
  public:
    explicit system_theme(HWND window);
    system_theme(const system_theme&) = delete;
    system_theme(system_theme&&) = delete;
    auto operator=(const system_theme&) -> system_theme& = delete;
    auto operator=(system_theme&&) -> system_theme& = delete;
    ~system_theme();

    // Takes every message of the window, because Windows reports some changes only there.
    void inspect(UINT message, WPARAM wparam) const;

  private:
    // Keeps C++/WinRT out of this header.
    class listener;
    HWND target;
    std::unique_ptr<listener> settings;
};
