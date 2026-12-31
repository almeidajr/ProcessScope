#pragma once
#include "monitoring.h"
#include "monitoring_view.h"
#include "monitoring_worker.h"
#include "system_theme.h"
#include "window_style.h"
#include <Windows.h>
// WIL offers its COM types only after this header.
#include <objbase.h>

#include <array>
#include <chrono>
#include <exception>
#include <functional>
#include <memory>
#include <oleacc.h>
#include <optional>
#include <string>
#include <vector>
#include <wil/com.h>
#include <wil/resource.h>

inline constexpr WORD pause_or_resume_command = 101;
// The WM_COMMAND number of the first of interval_choices. The others follow in their order.
inline constexpr WORD first_interval_command = 110;

// Returns the result of a message, or nothing for the default handling.
using message_handler = std::function<std::optional<LRESULT>(UINT message, WPARAM wparam, LPARAM lparam)>;

// The window sends itself this message when another program blocks the clipboard. The default handling plays a sound.
inline constexpr UINT copy_failed = WM_USER + 103;

struct window_fonts
{
    wil::unique_hfont text;
    wil::unique_hfont numbers;
    wil::unique_hfont icons;
};

struct shown_row
{
    std::array<std::string, table_headings.size()> cells;
    process_mark mark = process_mark::none;
};

// What the table itself does not store.
struct table_memory
{
    std::vector<shown_row> rows;
    // In the table or its header.
    std::optional<LPARAM> last_pointer;
};

class main_window
{
  public:
    // Creates the window hidden and starts monitoring. The handler, if any, gets each message except WM_DESTROY first.
    // Throws if the window cannot start.
    main_window(monitoring_api source, message_handler first_handler);
    // The last function reads the screen reader flag of Windows.
    main_window(monitoring_api source, message_handler first_handler, std::function<bool()> flag_reader);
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
    auto handle_message(UINT message, WPARAM wparam, LPARAM lparam) -> std::optional<LRESULT>;
    auto handle_notification(LPARAM lparam) -> std::optional<LRESULT>;
    auto handle_command(WORD command) -> std::optional<LRESULT>;
    void handle_table_input(UINT message, LPARAM lparam);

    // Takes the LPARAM of WM_CONTEXTMENU.
    void open_table_menu(LPARAM lparam);
    void copy_row() const;

    void create_controls();
    void open_at_default_size();
    void apply_style(const RECT& area);
    void apply_colors() const;
    void limit_size(MINMAXINFO& limits) const;
    void lay_out() const;
    void draw_message(const DRAWITEMSTRUCT& drawing) const;
    void start_monitoring();
    void change_session(session_change change);
    void open_interval_menu() const;
    void show_update();
    // Belongs after every change to the view. Changes only what differs from what is shown, because each change can
    // raise an event for screen readers.
    void refresh();
    void show_rows();
    void show_sorting() const;
    void show_message() const;
    void show_interval() const;

    // Declared first, so that it outlives everything that uses COM.
    wil::unique_couninitialize_call com = wil::CoInitializeEx(COINIT_APARTMENTTHREADED);
    monitoring_api api;
    message_handler handler;
    std::function<bool()> read_screen_reader_flag;
    monitoring_view view{*std::chrono::current_zone()};
    HWND window = nullptr;
    HWND pause_button = nullptr;
    HWND interval_button = nullptr;
    // Gives the interval button a name without the arrow, and makes the message bar a live region.
    wil::com_ptr<IAccPropServices> accessible_names =
        wil::CoCreateInstance<CAccPropServices, IAccPropServices>(CLSCTX_INPROC_SERVER);
    // Hidden. Its text is the accessible name of the table.
    HWND table_label = nullptr;
    HWND table = nullptr;
    table_memory memory;
    HWND status_line = nullptr;
    HWND message_bar = nullptr;
    style_settings settings;
    window_style style = choose_style(settings);
    window_fonts fonts;
    // Exists from WM_CREATE until WM_DESTROY.
    std::unique_ptr<system_theme> theme;
    // Exists from the end of WM_CREATE until WM_DESTROY.
    std::unique_ptr<monitoring_worker> worker;
    std::exception_ptr failure;
};

auto describe_failure(const std::exception_ptr& failure, bool has_started) -> std::wstring;
