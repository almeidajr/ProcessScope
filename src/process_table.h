#pragma once
#include "monitoring_view.h"
#include "window_style.h"
#include <Windows.h>
#include <array>
#include <optional>
#include <string>
#include <vector>

// The table sends this to the window, without data, for mouse or keyboard input. Dialog messages use the first WM_USER
// numbers.
inline constexpr UINT table_input = WM_USER + 100;

// The commands of the table's menu. The first command numbers belong to standard buttons, such as IDOK.
inline constexpr WORD update_row_order = 100;
inline constexpr WORD copy_selected_row = 120;
// Sorts by the first column. The others follow in their order. The table also sends these for a clicked heading.
inline constexpr WORD first_sort_command = 130;

// Belong to the window.
struct table_fonts
{
    HFONT text = nullptr;
    HFONT numbers = nullptr;
};

// Shows the rows and the sorting of the view, and writes the position of the user back to it.
class process_table
{
  public:
    // The view must outlive the table. The first apply_style sets the fonts.
    process_table(HWND window, monitoring_view& shown_view, const window_style& initial_style);
    process_table(const process_table&) = delete;
    process_table(process_table&&) = delete;
    auto operator=(const process_table&) -> process_table& = delete;
    auto operator=(process_table&&) -> process_table& = delete;
    // The controls belong to the window, which destroys them.
    ~process_table() = default;

    // To place and focus the table.
    [[nodiscard]] auto handle() const -> HWND;

    // The height that shows this many rows below the header.
    [[nodiscard]] auto height_of(int rows) const -> int;

    // Changes only what differs from what is shown.
    void show();

    // Uses the fonts until the next call.
    void apply_style(const window_style& next_style, table_fonts next_fonts);
    // Leaves the drawing of the new colors to the window.
    void apply_colors(const color_style& colors);

    // Takes the LPARAM of WM_NOTIFY. Returns nothing for the default handling.
    [[nodiscard]] auto answer(LPARAM lparam) -> std::optional<LRESULT>;

    // Takes the LPARAM of WM_CONTEXTMENU. Returns the chosen command, or 0, after the menu has closed, and possibly
    // also the window.
    [[nodiscard]] auto open_menu(LPARAM lparam) const -> WORD;

  private:
    struct shown_row
    {
        std::array<std::string, table_headings.size()> cells;
        process_mark mark = process_mark::none;
    };

    void show_rows();
    void show_sorting() const;

    monitoring_view& view;
    window_style style;
    table_fonts fonts;
    // Hidden. Its text is the accessible name of the table.
    HWND label;
    HWND table;
    // The table itself does not store them.
    std::vector<shown_row> shown_rows;
    // In the table or its header.
    std::optional<LPARAM> last_pointer;
};
