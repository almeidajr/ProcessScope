#pragma once
#include "monitoring_view.h"
#include <Windows.h>
#include <string_view>

// The commands of the window. The first command numbers belong to standard buttons, such as IDOK.
inline constexpr WORD update_row_order = 100;
inline constexpr WORD pause_or_resume_command = 101;
inline constexpr WORD choose_interval_command = 102;
inline constexpr WORD go_to_filter_box = 103;
inline constexpr WORD go_to_table = 104;
inline constexpr WORD apply_typed_filter = 105;
// The first of interval_choices. The others follow in their order.
inline constexpr WORD first_interval_command = 110;
inline constexpr WORD copy_selected_row = 120;
static_assert(first_interval_command + interval_choices.size() <= copy_selected_row);
// Sorts by the first column. The others follow in their order. The table also sends these for a clicked heading.
inline constexpr WORD first_sort_command = 130;
// Not a command: the notifications of the filter box and Enter in it arrive with this number.
inline constexpr WORD filter_box_number = 140;
static_assert(first_sort_command + table_headings.size() <= filter_box_number);

inline constexpr std::string_view copy_command_text = "Copy";
inline constexpr std::string_view sort_command_text = "Sort by";
inline constexpr std::string_view update_order_command_text = "Update row order";
inline constexpr std::string_view filter_box_text = "Filter by name or PID";

struct shortcut
{
    WORD command;
    // Flags of ACCEL.
    BYTE modifiers;
    WORD key;
    std::string_view key_text;
};

inline constexpr shortcut update_order_shortcut{
    .command = update_row_order, .modifiers = 0, .key = VK_F5, .key_text = "F5"};
inline constexpr shortcut filter_box_shortcut{
    .command = go_to_filter_box, .modifiers = FCONTROL, .key = 'F', .key_text = "Ctrl+F"};
inline constexpr shortcut copy_shortcut{
    .command = copy_selected_row, .modifiers = FCONTROL, .key = 'C', .key_text = "Ctrl+C"};

// The messages of the window, without data. Dialog functions use the first WM_USER numbers.

// The table sends this for mouse or keyboard input.
inline constexpr UINT table_input = WM_USER + 100;
// Posted when the Windows colors or text size may have changed. Windows documents no order for the events of a contrast
// theme, so the window reads the settings only when it handles this message, and the last state wins.
inline constexpr UINT settings_changed = WM_USER + 101;
inline constexpr UINT open_menu = WM_USER + 102;
// The window sends itself this message when another program blocks the clipboard. The default handling plays a sound.
inline constexpr UINT copy_failed = WM_USER + 103;
inline constexpr UINT update_ready = WM_APP;
