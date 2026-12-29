// PROTOTYPE, throwaway. Answers https://github.com/almeidajr/ProcessScope/issues/99
// Three variants of the live process table on the real monitoring engine: --variant=A|B|C, or Ctrl+1/2/3 while running.
//   A Live:    rows re-sort on every observation, a Change column, ended rows stay in place for 3 s.
//   B Settled (chosen): values update live, but rows move, appear and leave only every 5 s, and not while the table is in use.
//   C Split:   rows never move until F5 or a header click; starts and ends go to a separate list below.
// The Prototype menu changes each choice on its own. --bench=<file> measures every combination and exits.
#include "monitoring.h"
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <initguid.h>
#include <oleacc.h>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <exception>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' "\
                        "processorArchitecture='amd64' publicKeyToken='6595b64144ccf1df' language='*'\"")

using namespace std::chrono_literals;
using steady = std::chrono::steady_clock;
using milliseconds = std::chrono::duration<double, std::milli>;

// ---------------------------------------------------------------------------------------------- handoff

struct interruption_summary
{
    std::uint64_t observations = 0;
    std::uint64_t failed = 0;
    std::uint64_t degraded = 0;
};

struct display_update
{
    std::optional<monitoring_observation> observation;
    interruption_summary since_last_display;
    std::exception_ptr failure;
};

class pending_observation
{
  public:
    [[nodiscard]] auto hand_off(monitoring_observation observation) -> bool
    {
        std::optional<monitoring_observation> replaced;
        const std::scoped_lock lock{guard};
        ++summary.observations;
        summary.failed += observation.outcome ? 0 : 1;
        summary.degraded += observation.outcome && observation.outcome->cause ? 1 : 0;
        replaced = std::exchange(pending, std::move(observation));
        return !std::exchange(is_wake_posted, true);
    }
    [[nodiscard]] auto fail(std::exception_ptr error) -> bool
    {
        const std::scoped_lock lock{guard};
        failure = std::move(error);
        return !std::exchange(is_wake_posted, true);
    }
    auto take() -> display_update
    {
        const std::scoped_lock lock{guard};
        is_wake_posted = false;
        return {std::exchange(pending, std::nullopt), std::exchange(summary, {}), std::exchange(failure, nullptr)};
    }

  private:
    std::mutex guard;
    std::optional<monitoring_observation> pending;
    interruption_summary summary;
    std::exception_ptr failure;
    bool is_wake_posted = false;
};

// ---------------------------------------------------------------------------------------------- table state

enum class column { name, pid, cpu, working_set, private_bytes, change };
enum class movement { live, settled, manual };
enum class changes { marked_column, inline_text, separate_list };
enum class mark { none, arrived, ended, unknown };

struct shown_process
{
    std::uint32_t pid;
    std::wstring name;
    std::optional<std::int64_t> creation_time;
    std::optional<process_memory> memory;
    std::optional<double> cpu;
    mark state = mark::none;
    steady::time_point marked_at{};
    double last_cpu = -1; // Keeps an ended row where it was.
};

struct options
{
    std::vector<column> columns;
    column sort_by;
    bool is_descending;
    movement moves;
    changes shows;
    int decimals;
    bool sorts_by_shown_cpu; // Values that look equal are ties.
    bool counts_at_tail;     // Insert and delete at the end instead of LVM_SETITEMCOUNT.
    bool pins_selection;     // Scroll so that the selected row stays where it is on screen.
};

static auto variant(wchar_t letter) -> options
{
    using enum column;
    switch (letter)
    {
    case L'B':
        return {{name, pid, cpu, working_set, private_bytes}, cpu, true, movement::settled, changes::inline_text, 1, true, true, false};
    case L'C':
        return {{pid, name, cpu, working_set, private_bytes}, name, false, movement::manual, changes::separate_list, 1, true, true, false};
    default:
        return {{name, pid, cpu, working_set, private_bytes, change}, cpu, true, movement::live, changes::marked_column, 2, false, false, false};
    }
}

static constexpr auto mark_time = 3s;
static constexpr auto settle_time = 5s;
static constexpr auto in_use_time = 3s;

// Without a creation time on both sides, the same PID and name is the best available evidence.
static auto is_same_process(const shown_process& a, const shown_process& b) -> bool
{
    return a.pid == b.pid && a.name == b.name &&
           (!a.creation_time || !b.creation_time || a.creation_time == b.creation_time);
}

static auto widen(std::string_view text) -> std::wstring
{
    std::wstring wide(text.size(), L'\0');
    wide.resize(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(),
                                    static_cast<int>(wide.size())));
    return wide;
}

static auto shown_cpu(double value) -> double
{
    return value > 0 && value < 0.1 ? 0.05 : std::round(value * 10) / 10;
}

class table_state
{
  public:
    std::vector<shown_process> rows;
    int waiting = 0; // Arrivals not shown until the rows may move.
    bool has_baseline = false;
    bool was_degraded = false;
    steady::time_point sorted_at{};

    struct change_event
    {
        bool is_start;
        std::uint32_t pid;
        std::wstring name;
    };

    // Compares with what was last shown, so skipped observations cannot hide a change.
    auto apply(const observed_snapshot& snapshot, const options& chosen, bool can_move, bool is_comparable)
        -> std::vector<change_event>
    {
        const auto now = steady::now();
        std::vector<change_event> events;
        std::vector<shown_process> current;
        std::unordered_multimap<std::uint32_t, std::size_t> by_pid;
        for (const auto& [row, engine_change, cpu] : snapshot.processes)
        {
            by_pid.emplace(row.info.pid, current.size());
            current.push_back({.pid = row.info.pid, .name = widen(row.info.executable), .creation_time = row.creation_time,
                               .memory = row.memory, .cpu = cpu,
                               .marked_at = now});
        }
        const bool marks = has_baseline && is_comparable;
        // A degraded capture has no creation times at all. The status line says so once, instead of every row.
        const bool has_identities = !snapshot.cause && !std::exchange(was_degraded, snapshot.cause.has_value());
        std::vector<bool> is_used(current.size());
        std::vector<shown_process> next;
        for (auto& old : rows)
        {
            std::optional<std::size_t> match;
            const auto [first, last] = by_pid.equal_range(old.pid);
            for (auto i = first; i != last && old.state != mark::ended; ++i)
            {
                if (!is_used[i->second] && is_same_process(old, current[i->second]))
                {
                    match = i->second;
                }
            }
            if (match)
            {
                is_used[*match] = true;
                auto updated = std::move(current[*match]);
                // PID 0 is idle time, which cannot restart.
                if (marks && has_identities && updated.pid != 0 && (!updated.creation_time || !old.creation_time))
                {
                    updated.state = mark::unknown;
                }
                if (!updated.creation_time)
                {
                    updated.creation_time = old.creation_time; // Lets recovery confirm or reject the match.
                }
                if (updated.state == mark::none && old.state == mark::arrived && now - old.marked_at < mark_time)
                {
                    updated.state = old.state;
                    updated.marked_at = old.marked_at;
                }
                updated.last_cpu = updated.cpu.value_or(-1);
                next.push_back(std::move(updated));
                continue;
            }
            if (old.state != mark::ended)
            {
                if (marks)
                {
                    events.push_back({false, old.pid, old.name});
                }
                old.state = mark::ended;
                old.marked_at = marks ? now : steady::time_point{};
                old.cpu.reset();
            }
            const bool can_leave = chosen.shows == changes::separate_list || (can_move && now - old.marked_at >= mark_time);
            if (!can_leave)
            {
                next.push_back(std::move(old));
            }
        }
        waiting = 0;
        for (std::size_t i = 0; i < current.size(); ++i)
        {
            if (is_used[i])
            {
                continue;
            }
            // A settled table shows the arrival later, and marks it from then.
            if (chosen.moves == movement::settled && !can_move && has_baseline)
            {
                ++waiting;
                continue;
            }
            if (marks)
            {
                current[i].state = mark::arrived;
                events.push_back({true, current[i].pid, current[i].name});
            }
            current[i].last_cpu = current[i].cpu.value_or(-1);
            next.push_back(std::move(current[i]));
        }
        rows = std::move(next);
        if (can_move || !has_baseline)
        {
            sort(chosen);
        }
        has_baseline = true;
        return events;
    }

    void sort(const options& chosen)
    {
        sorted_at = steady::now();
        // Unavailable values come last in both directions. Ties go by name, then PID, always ascending.
        const auto key = [&chosen](const shown_process& row) -> double {
            switch (chosen.sort_by)
            {
            case column::pid:
                return row.pid;
            case column::cpu:
                return row.last_cpu < 0 ? -1 : chosen.sorts_by_shown_cpu ? shown_cpu(row.last_cpu) : row.last_cpu;
            case column::working_set:
                return row.memory ? static_cast<double>(row.memory->working_set) : -1;
            case column::private_bytes:
                return row.memory ? static_cast<double>(row.memory->private_bytes) : -1;
            case column::change:
                return row.state == mark::none ? -1 : 4 - static_cast<int>(row.state);
            default:
                return 0;
            }
        };
        std::ranges::stable_sort(rows, [&](const shown_process& a, const shown_process& b) {
            const auto x = key(a);
            const auto y = key(b);
            if (x != y)
            {
                return x < 0 || y < 0 ? y < 0 : chosen.is_descending ? x > y : x < y;
            }
            if (const auto order = CompareStringOrdinal(a.name.c_str(), -1, b.name.c_str(), -1, TRUE); order != CSTR_EQUAL)
            {
                return (order == CSTR_LESS_THAN) != (chosen.sort_by == column::name && chosen.is_descending);
            }
            return a.pid < b.pid;
        });
    }

    auto find(const shown_process& wanted) const -> int
    {
        const auto found = std::ranges::find_if(rows, [&](const auto& row) { return is_same_process(row, wanted); });
        return found == rows.end() ? -1 : static_cast<int>(found - rows.begin());
    }
};

static auto heading(column which) -> const wchar_t*
{
    static constexpr std::array names{L"Name", L"PID", L"CPU", L"Working Set (MiB)", L"Private Bytes (MiB)", L"Change"};
    return names[static_cast<std::size_t>(which)];
}

static auto mib(std::uint64_t bytes, int decimals) -> std::wstring
{
    const auto value = static_cast<double>(bytes) / 1048576;
    const auto smallest = std::pow(10, -decimals);
    return bytes != 0 && value < smallest / 2 ? std::format(L"<{:.{}f}", smallest, decimals)
                                             : std::format(L"{:.{}f}", value, decimals);
}

static auto cell(const shown_process& row, column which, const options& chosen) -> std::wstring
{
    const auto unavailable = row.state == mark::ended ? L"" : L"N/A";
    switch (which)
    {
    case column::name:
        if (chosen.shows == changes::inline_text && row.state != mark::none)
        {
            return row.name + (row.state == mark::arrived ? L" (new)" : row.state == mark::ended ? L" (ended)" : L" (may have restarted)");
        }
        return row.name;
    case column::pid:
        return std::to_wstring(row.pid);
    case column::cpu:
        return !row.cpu ? unavailable : *row.cpu > 0 && *row.cpu < 0.1 ? L"<0.1%" : std::format(L"{:.1f}%", shown_cpu(*row.cpu));
    case column::working_set:
        return row.memory && row.state != mark::ended ? mib(row.memory->working_set, chosen.decimals) : unavailable;
    case column::private_bytes:
        return row.memory && row.state != mark::ended ? mib(row.memory->private_bytes, chosen.decimals) : unavailable;
    case column::change:
        return row.state == mark::arrived ? L"New" : row.state == mark::ended ? L"Ended" : row.state == mark::unknown ? L"Unknown" : L"";
    }
    return {};
}

// ---------------------------------------------------------------------------------------------- window

static constexpr UINT observation_ready = WM_APP + 1;

enum command : int
{
    show_a = 100, show_b, show_c, previous_variant, next_variant,
    sort_now, sort_first, // One command for each column follows.
    move_live = 120, move_settled, move_manual,
    changes_column, changes_inline, changes_list,
    toggle_shown_cpu = 130, toggle_tail_count, toggle_pin,
    interval_100 = 140, interval_500, interval_1000, interval_2000,
    simulate_processes = 150, simulate_fallback, simulate_failure, simulate_stall
};

struct simulation
{
    std::atomic<bool> has_fallback = false;
    std::atomic<bool> has_failure = false;
};

struct timings
{
    std::vector<double> update, list, paint;
    std::uint64_t refreshes = 0, visible_moved = 0, selection_moved = 0, count_changed = 0;
};

static auto percentile(std::vector<double> values, double rank) -> double
{
    if (values.empty())
    {
        return 0;
    }
    std::ranges::sort(values);
    return values[static_cast<std::size_t>(rank * static_cast<double>(values.size() - 1))];
}

class main_window
{
  public:
    HWND handle = nullptr;
    HWND list = nullptr;
    timings measured;
    table_state table;
    options chosen;
    wchar_t letter;

    main_window(wchar_t first, std::chrono::milliseconds period) : chosen{variant(first)}, letter{first}, interval{period} {}

    void create()
    {
        const auto instance = GetModuleHandleW(nullptr);
        const WNDCLASSEXW type{.cbSize = sizeof(WNDCLASSEXW), .lpfnWndProc = &procedure, .hInstance = instance,
                               .hIcon = LoadIconW(nullptr, IDI_APPLICATION), .hCursor = LoadCursorW(nullptr, IDC_ARROW),
                               .hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1), .lpszClassName = L"ProcessScopePrototype"};
        THROW_LAST_ERROR_IF(RegisterClassExW(&type) == 0);
        const auto dpi = GetDpiForSystem();
        THROW_LAST_ERROR_IF_NULL(CreateWindowExW(0, type.lpszClassName, L"ProcessScope prototype", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                                 CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(900, dpi, 96), MulDiv(760, dpi, 96),
                                                 nullptr, build_menu(), instance, this));
    }

    void choose(wchar_t next)
    {
        letter = next;
        chosen = variant(next);
        rebuild();
    }

    void rebuild()
    {
        const auto selected = selected_process();
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        while (ListView_DeleteColumn(list, 0) != FALSE)
        {
        }
        for (int i = 0; i < static_cast<int>(chosen.columns.size()); ++i)
        {
            const auto which = chosen.columns[i];
            static constexpr std::array widths{260, 80, 80, 130, 140, 90};
            LVCOLUMNW added{.mask = LVCF_FMT | LVCF_WIDTH | LVCF_TEXT,
                            .fmt = which == column::name || which == column::pid || which == column::change ? LVCFMT_LEFT : LVCFMT_RIGHT,
                            .cx = scaled(widths[static_cast<std::size_t>(which)]),
                            .pszText = const_cast<wchar_t*>(heading(which))};
            ListView_InsertColumn(list, i, &added);
        }
        table.sort(chosen);
        ListView_SetItemCountEx(list, static_cast<int>(table.rows.size()), 0);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        if (selected)
        {
            select(table.find(*selected));
        }
        show_sort_arrow();
        ShowWindow(change_list, chosen.shows == changes::separate_list ? SW_SHOW : SW_HIDE);
        layout();
        InvalidateRect(handle, nullptr, TRUE);
        measured = {};
        update_menu();
        update_status();
    }

    void set_interval(std::chrono::milliseconds next)
    {
        interval = next;
        start_worker();
    }

    void select(int index)
    {
        if (index >= 0)
        {
            ListView_SetItemState(list, index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        }
    }

    void set_simulated_processes(bool is_on)
    {
        has_processes = is_on;
        is_on ? SetTimer(handle, 1, 700, nullptr) : KillTimer(handle, 1);
        update_menu();
    }

    std::exception_ptr failure;

  private:
    HWND change_list = nullptr, status = nullptr, bar = nullptr, previous = nullptr, next = nullptr;
    wil::unique_hfont font;
    UINT dpi = 96;
    std::chrono::milliseconds interval;
    pending_observation pending;
    std::jthread worker;
    simulation simulated;
    bool has_processes = false;
    steady::time_point used_at{};
    std::wstring health = L"Starting";
    std::wstring skipped;
    steady::time_point skipped_at{};
    std::wstring lost_selection;
    std::uint64_t number = 0;
    std::optional<observed_snapshot> latest;
    struct logged_change
    {
        std::wstring time, what, pid, name;
    };
    std::deque<logged_change> log;

    auto scaled(int value) const -> int { return MulDiv(value, static_cast<int>(dpi), 96); }

    static auto CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept -> LRESULT
    {
        if (message == WM_NCCREATE)
        {
            auto* const created = static_cast<main_window*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            created->handle = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
        }
        auto* const self = reinterpret_cast<main_window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self != nullptr && (!self->failure || message == WM_DESTROY))
        {
            try
            {
                if (const auto result = self->handle_message(message, wparam, lparam))
                {
                    return *result;
                }
            }
            catch (...)
            {
                self->failure = std::current_exception();
                if (message == WM_CREATE)
                {
                    return -1;
                }
                PostMessageW(window, WM_CLOSE, 0, 0);
            }
        }
        return DefWindowProcW(window, message, wparam, lparam);
    }

    // Notes when the table was last used, so that a settled table holds still.
    static auto CALLBACK list_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR data) noexcept -> LRESULT
    {
        static LPARAM last_pointer = 0;
        auto* const self = reinterpret_cast<main_window*>(data);
        if ((message == WM_MOUSEMOVE && std::exchange(last_pointer, lparam) != lparam) || message == WM_KEYDOWN ||
            message == WM_MOUSEWHEEL || message == WM_VSCROLL || message == WM_LBUTTONDOWN)
        {
            self->used_at = steady::now();
        }
        return DefSubclassProc(window, message, wparam, lparam);
    }

    auto handle_message(UINT message, WPARAM wparam, LPARAM lparam) -> std::optional<LRESULT>
    {
        switch (message)
        {
        case WM_CREATE:
            create_children();
            start_worker();
            return 0;
        case WM_SIZE:
            layout();
            return 0;
        case WM_SETFOCUS:
            SetFocus(list);
            return 0;
        case WM_DPICHANGED:
            change_dpi(HIWORD(wparam), *reinterpret_cast<RECT*>(lparam));
            return 0;
        case WM_CTLCOLORSTATIC:
            if (reinterpret_cast<HWND>(lparam) == bar)
            {
                static const wil::unique_hbrush yellow{CreateSolidBrush(RGB(255, 226, 110))};
                SetBkColor(reinterpret_cast<HDC>(wparam), RGB(255, 226, 110));
                SetTextColor(reinterpret_cast<HDC>(wparam), RGB(0, 0, 0));
                return reinterpret_cast<LRESULT>(yellow.get());
            }
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
        case WM_COMMAND:
            run_command(LOWORD(wparam));
            return 0;
        case WM_NOTIFY:
            return handle_notification(*reinterpret_cast<NMHDR*>(lparam));
        case WM_TIMER:
            start_child();
            return 0;
        case observation_ready:
            refresh();
            return 0;
        case WM_DESTROY:
            worker = {};
            std::ignore = pending.take();
            PostQuitMessage(0);
            return 0;
        default:
            return std::nullopt;
        }
    }

    void create_children()
    {
        dpi = GetDpiForWindow(handle);
        const auto child = [this](const wchar_t* type, const wchar_t* text, DWORD style, int id) {
            return THROW_LAST_ERROR_IF_NULL(CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, handle,
                                                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr));
        };
        constexpr DWORD list_style = LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_SINGLESEL | WS_TABSTOP;
        list = child(WC_LISTVIEWW, L"Processes", list_style, 1);
        change_list = child(WC_LISTVIEWW, L"Recent changes", list_style, 2);
        status = child(WC_STATICW, L"", SS_LEFTNOWORDWRAP | SS_CENTERIMAGE | SS_NOPREFIX, 3);
        previous = child(WC_BUTTONW, L"\u25C0", WS_TABSTOP, previous_variant);
        bar = child(WC_STATICW, L"", SS_CENTER | SS_CENTERIMAGE | SS_NOPREFIX, 4);
        next = child(WC_BUTTONW, L"\u25B6", WS_TABSTOP, next_variant);
        for (const auto window : {list, change_list})
        {
            ListView_SetExtendedListViewStyle(window, LVS_EX_DOUBLEBUFFER | LVS_EX_FULLROWSELECT);
        }
        SetWindowSubclass(list, &list_procedure, 0, reinterpret_cast<DWORD_PTR>(this));
        // A list view does not expose its window text as its name.
        const auto names = wil::CoCreateInstance<IAccPropServices>(CLSID_AccPropServices);
        THROW_IF_FAILED(names->SetHwndPropStr(list, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF, PROPID_ACC_NAME, L"Processes"));
        THROW_IF_FAILED(names->SetHwndPropStr(change_list, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF, PROPID_ACC_NAME, L"Recent changes"));
        int position = 0;
        for (const auto& [text, width] : {std::pair{L"Time", 90}, {L"Change", 90}, {L"PID", 80}, {L"Name", 300}})
        {
            LVCOLUMNW added{.mask = LVCF_WIDTH | LVCF_TEXT, .cx = scaled(width), .pszText = const_cast<wchar_t*>(text)};
            ListView_InsertColumn(change_list, position++, &added);
        }
        set_font();
        rebuild();
    }

    void set_font()
    {
        NONCLIENTMETRICSW metrics{.cbSize = sizeof(NONCLIENTMETRICSW)};
        THROW_IF_WIN32_BOOL_FALSE(SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi));
        wil::unique_hfont created{CreateFontIndirectW(&metrics.lfMessageFont)};
        for (const auto window : {list, change_list, status, bar, previous, next})
        {
            SendMessageW(window, WM_SETFONT, reinterpret_cast<WPARAM>(created.get()), TRUE);
        }
        font = std::move(created);
    }

    void change_dpi(UINT changed, const RECT& suggested)
    {
        const auto old = static_cast<int>(std::exchange(dpi, changed));
        set_font();
        for (const auto window : {list, change_list})
        {
            for (int i = 0; i < Header_GetItemCount(ListView_GetHeader(window)); ++i)
            {
                ListView_SetColumnWidth(window, i, MulDiv(ListView_GetColumnWidth(window, i), static_cast<int>(dpi), old));
            }
        }
        SetWindowPos(handle, nullptr, suggested.left, suggested.top, suggested.right - suggested.left, suggested.bottom - suggested.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void layout()
    {
        RECT area{};
        GetClientRect(handle, &area);
        const int line = scaled(26);
        const int bottom = area.bottom - (2 * line);
        const int split = chosen.shows == changes::separate_list ? bottom * 7 / 10 : bottom;
        MoveWindow(list, 0, 0, area.right, split, TRUE);
        MoveWindow(change_list, 0, split + scaled(4), area.right, bottom - split - scaled(4), TRUE);
        MoveWindow(status, scaled(8), bottom, area.right - scaled(8), line, TRUE);
        MoveWindow(previous, 0, bottom + line, line * 2, line, TRUE);
        MoveWindow(bar, line * 2, bottom + line, area.right - (line * 4), line, TRUE);
        MoveWindow(next, area.right - (line * 2), bottom + line, line * 2, line, TRUE);
    }

    static auto build_menu() -> HMENU
    {
        const auto add = [](HMENU menu, int id, const wchar_t* text) { AppendMenuW(menu, MF_STRING, static_cast<UINT_PTR>(id), text); };
        const auto line = [](HMENU menu) { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); };
        const auto root = CreateMenu();
        const auto variants = CreatePopupMenu();
        add(variants, show_a, L"&A  Live: rows move on every observation\tCtrl+1");
        add(variants, show_b, L"&B  Settled: rows move every 5 s, not while in use\tCtrl+2");
        add(variants, show_c, L"&C  Split: rows stay, changes in their own list\tCtrl+3");
        const auto sorting = CreatePopupMenu();
        for (int i = 0; i < 6; ++i)
        {
            add(sorting, sort_first + i, std::format(L"{}\tAlt+{}", heading(static_cast<column>(i)), i + 1).c_str());
        }
        line(sorting);
        add(sorting, sort_now, L"Sort &now\tF5");
        const auto prototype = CreatePopupMenu();
        add(prototype, move_live, L"Rows move on every observation");
        add(prototype, move_settled, L"Rows move every 5 s, not while in use");
        add(prototype, move_manual, L"Rows move only on F5 or a header click");
        line(prototype);
        add(prototype, changes_column, L"Changes in a column");
        add(prototype, changes_inline, L"Changes in the name, with color");
        add(prototype, changes_list, L"Changes in a separate list");
        line(prototype);
        add(prototype, toggle_shown_cpu, L"CPU values that look equal are ties");
        add(prototype, toggle_tail_count, L"Change the row count quietly (insert and delete at the end)");
        add(prototype, toggle_pin, L"Keep the selected row still on screen");
        const auto simulate = CreatePopupMenu();
        add(simulate, interval_100, L"Observe every 100 ms");
        add(simulate, interval_500, L"Observe every 500 ms");
        add(simulate, interval_1000, L"Observe every 1 s");
        add(simulate, interval_2000, L"Observe every 2 s");
        line(simulate);
        add(simulate, simulate_processes, L"Start short-lived &processes\tCtrl+P");
        add(simulate, simulate_fallback, L"&Degraded captures (no creation time, CPU or memory)\tCtrl+D");
        add(simulate, simulate_failure, L"&Failed captures\tCtrl+F");
        add(simulate, simulate_stall, L"Block the window for 5 s, to &skip observations\tCtrl+S");
        AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(variants), L"&Variant");
        AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(sorting), L"S&ort");
        AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(prototype), L"&Mix");
        AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(simulate), L"S&imulate");
        return root;
    }

    void update_menu()
    {
        const auto menu = GetMenu(handle);
        const auto check = [menu](int id, bool is_on) { CheckMenuItem(menu, static_cast<UINT>(id), is_on ? MF_CHECKED : MF_UNCHECKED); };
        for (int i = 0; i < 3; ++i)
        {
            check(show_a + i, letter == L'A' + i);
            check(move_live + i, static_cast<int>(chosen.moves) == i);
            check(changes_column + i, static_cast<int>(chosen.shows) == i);
        }
        for (int i = 0; i < 6; ++i)
        {
            check(sort_first + i, static_cast<int>(chosen.sort_by) == i);
        }
        check(toggle_shown_cpu, chosen.sorts_by_shown_cpu);
        check(toggle_tail_count, chosen.counts_at_tail);
        check(toggle_pin, chosen.pins_selection);
        check(interval_100, interval == 100ms);
        check(interval_500, interval == 500ms);
        check(interval_1000, interval == 1s);
        check(interval_2000, interval == 2s);
        check(simulate_processes, has_processes);
        check(simulate_fallback, simulated.has_fallback);
        check(simulate_failure, simulated.has_failure);
    }

    void run_command(int id)
    {
        if (id >= show_a && id <= show_c)
        {
            return choose(static_cast<wchar_t>(L'A' + id - show_a));
        }
        if (id == previous_variant || id == next_variant)
        {
            return choose(static_cast<wchar_t>(L'A' + ((letter - L'A' + (id == next_variant ? 1 : 2)) % 3)));
        }
        if (id >= sort_first && id < sort_first + 6)
        {
            return sort_by(static_cast<column>(id - sort_first));
        }
        if (id >= move_live && id <= move_manual)
        {
            chosen.moves = static_cast<movement>(id - move_live);
            return rebuild();
        }
        if (id >= changes_column && id <= changes_list)
        {
            chosen.shows = static_cast<changes>(id - changes_column);
            std::erase(chosen.columns, column::change);
            if (chosen.shows == changes::marked_column)
            {
                chosen.columns.push_back(column::change);
            }
            return rebuild();
        }
        switch (id)
        {
        case sort_now:
            // Also shows waiting arrivals.
            show_rows([this] { latest ? void(table.apply(*latest, chosen, true, true)) : table.sort(chosen); });
            return update_status();
        case toggle_shown_cpu:
            chosen.sorts_by_shown_cpu = !chosen.sorts_by_shown_cpu;
            break;
        case toggle_tail_count:
            chosen.counts_at_tail = !chosen.counts_at_tail;
            break;
        case toggle_pin:
            chosen.pins_selection = !chosen.pins_selection;
            break;
        case interval_100:
            set_interval(100ms);
            break;
        case interval_500:
            set_interval(500ms);
            break;
        case interval_1000:
            set_interval(1s);
            break;
        case interval_2000:
            set_interval(2s);
            break;
        case simulate_processes:
            set_simulated_processes(!has_processes);
            break;
        case simulate_fallback:
            simulated.has_fallback = !simulated.has_fallback;
            break;
        case simulate_failure:
            simulated.has_failure = !simulated.has_failure;
            break;
        case simulate_stall:
            Sleep(5000);
            break;
        default:
            break;
        }
        update_menu();
    }

    void sort_by(column which)
    {
        chosen.is_descending = chosen.sort_by == which && !chosen.is_descending;
        chosen.sort_by = which;
        show_rows([this] { table.sort(chosen); });
        show_sort_arrow();
        update_menu();
    }

    void show_sort_arrow()
    {
        const auto header = ListView_GetHeader(list);
        for (int i = 0; i < static_cast<int>(chosen.columns.size()); ++i)
        {
            HDITEMW item{.mask = HDI_FORMAT};
            Header_GetItem(header, i, &item);
            item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
            if (chosen.columns[i] == chosen.sort_by)
            {
                item.fmt |= chosen.is_descending ? HDF_SORTDOWN : HDF_SORTUP;
            }
            Header_SetItem(header, i, &item);
        }
    }

    auto handle_notification(NMHDR& header) -> std::optional<LRESULT>
    {
        if (header.code == LVN_GETDISPINFOW)
        {
            auto& item = reinterpret_cast<NMLVDISPINFOW&>(header).item;
            if ((item.mask & LVIF_TEXT) != 0)
            {
                std::wstring text;
                if (header.hwndFrom == list && item.iItem < static_cast<int>(table.rows.size()))
                {
                    text = cell(table.rows[item.iItem], chosen.columns[item.iSubItem], chosen);
                }
                else if (header.hwndFrom == change_list && item.iItem < static_cast<int>(log.size()))
                {
                    const auto& entry = log[item.iItem];
                    text = std::array{entry.time, entry.what, entry.pid, entry.name}[item.iSubItem];
                }
                wcsncpy_s(item.pszText, item.cchTextMax, text.c_str(), _TRUNCATE);
            }
            return 0;
        }
        if (header.hwndFrom != list)
        {
            return std::nullopt;
        }
        if (header.code == LVN_COLUMNCLICK)
        {
            sort_by(chosen.columns[reinterpret_cast<NMLISTVIEW&>(header).iSubItem]);
            return 0;
        }
        if (header.code == LVN_ODFINDITEMW)
        {
            const auto& wanted = reinterpret_cast<NMLVFINDITEMW&>(header);
            const std::wstring_view text{wanted.lvfi.psz};
            const auto count = static_cast<int>(table.rows.size());
            for (int step = 0; step < count; ++step)
            {
                const auto index = (wanted.iStart + step) % count;
                if (_wcsnicmp(table.rows[index].name.c_str(), text.data(), text.size()) == 0)
                {
                    return index;
                }
            }
            return -1;
        }
        if (header.code == NM_CUSTOMDRAW)
        {
            return color(reinterpret_cast<NMLVCUSTOMDRAW&>(header));
        }
        return std::nullopt;
    }

    auto color(NMLVCUSTOMDRAW& drawn) const -> LRESULT
    {
        HIGHCONTRASTW contrast{.cbSize = sizeof(HIGHCONTRASTW)};
        SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0);
        if (chosen.shows == changes::separate_list || (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0)
        {
            return CDRF_DODEFAULT;
        }
        if (drawn.nmcd.dwDrawStage == CDDS_PREPAINT)
        {
            return CDRF_NOTIFYITEMDRAW;
        }
        if (drawn.nmcd.dwDrawStage == CDDS_ITEMPREPAINT && drawn.nmcd.dwItemSpec < table.rows.size())
        {
            const auto state = table.rows[drawn.nmcd.dwItemSpec].state;
            if (state == mark::ended)
            {
                drawn.clrText = GetSysColor(COLOR_GRAYTEXT);
            }
            if (chosen.shows == changes::inline_text && state != mark::none)
            {
                drawn.clrTextBk = state == mark::arrived ? RGB(221, 244, 221) : state == mark::ended ? RGB(250, 226, 226) : RGB(255, 244, 206);
            }
        }
        return CDRF_DODEFAULT;
    }

    void start_worker()
    {
        worker = {};
        std::ignore = pending.take();
        number = 0;
        worker = std::jthread{[this, period = interval](const std::stop_token& stop) {
            try
            {
                monitoring_api api;
                api.capture = [this]() -> collection_result {
                    constexpr native_failure cause{.operation = native_operation::query, .status = static_cast<std::int32_t>(0xC0000001)};
                    if (simulated.has_failure)
                    {
                        return std::unexpected{collection_failure{.native = cause, .fallback = windows_failure{windows_operation::create_snapshot, 5}}};
                    }
                    auto result = collect_processes();
                    if (result && simulated.has_fallback)
                    {
                        result->cause = cause;
                        for (auto& row : result->rows)
                        {
                            row = {.info = std::move(row.info)};
                        }
                    }
                    return result;
                };
                run_monitoring({.interval = period, .cancellation = stop,
                                .consumer =
                                    [this](monitoring_observation observation) {
                                        if (pending.hand_off(std::move(observation)))
                                        {
                                            PostMessageW(handle, observation_ready, 0, 0);
                                        }
                                    }},
                               api);
            }
            catch (...)
            {
                if (pending.fail(std::current_exception()))
                {
                    PostMessageW(handle, observation_ready, 0, 0);
                }
            }
        }};
    }

    auto selected_process() const -> std::optional<shown_process>
    {
        const auto index = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        return index >= 0 && index < static_cast<int>(table.rows.size()) ? std::optional{table.rows[index]} : std::nullopt;
    }

    // Replaces the rows and moves the selection with its process.
    template <typename change_rows> void show_rows(change_rows change)
    {
        const auto begin = steady::now();
        const auto old_index = ListView_GetNextItem(list, -1, LVNI_SELECTED);
        const auto focused = ListView_GetNextItem(list, -1, LVNI_FOCUSED);
        const auto selected = selected_process();
        const auto top = ListView_GetTopIndex(list);
        const auto page = ListView_GetCountPerPage(list) + 1;
        std::vector<std::pair<std::uint32_t, std::optional<std::int64_t>>> visible;
        for (int i = top; i < std::min(top + page, static_cast<int>(table.rows.size())); ++i)
        {
            visible.emplace_back(table.rows[i].pid, table.rows[i].creation_time);
        }
        change();
        const auto changed = steady::now();
        const auto count = static_cast<int>(table.rows.size());
        const auto new_index = selected ? table.find(*selected) : -1;
        const auto old_count = ListView_GetItemCount(list);
        const bool will_scroll = chosen.pins_selection && new_index >= 0 && new_index != old_index;
        if (will_scroll)
        {
            SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        }
        const auto move_selection = [&] {
            if (selected && new_index < 0)
            {
                ListView_SetItemState(list, old_index, 0, LVIS_SELECTED);
                lost_selection = std::format(L"  \u2022  {} ({}) ended", selected->name, selected->pid);
            }
            else if (selected && new_index != old_index)
            {
                ListView_SetItemState(list, new_index, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                ++measured.selection_moved;
            }
            if (!selected && focused >= count && count > 0)
            {
                ListView_SetItemState(list, count - 1, LVIS_FOCUSED, LVIS_FOCUSED);
            }
        };
        // Shrinking first would clear a selection that is about to move up.
        if (count <= old_count)
        {
            move_selection();
        }
        if (count != old_count)
        {
            ++measured.count_changed;
            if (chosen.counts_at_tail && std::abs(count - old_count) < 50)
            {
                for (int i = old_count; i > count; --i)
                {
                    ListView_DeleteItem(list, i - 1);
                }
                for (int i = old_count; i < count; ++i)
                {
                    LVITEMW item{.iItem = i};
                    ListView_InsertItem(list, &item);
                }
            }
            else
            {
                ListView_SetItemCountEx(list, count, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
            }
        }
        if (count > old_count)
        {
            move_selection();
        }
        if (will_scroll)
        {
            RECT bounds{};
            ListView_GetItemRect(list, 0, &bounds, LVIR_BOUNDS);
            ListView_Scroll(list, 0, (new_index - old_index) * (bounds.bottom - bounds.top));
            SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        }
        const auto new_top = ListView_GetTopIndex(list);
        ListView_RedrawItems(list, new_top, std::min(new_top + page, count - 1));
        const auto listed = steady::now();
        UpdateWindow(list);
        const auto painted = steady::now();
        for (int i = 0; i < static_cast<int>(visible.size()) && top + i < count; ++i)
        {
            const auto& row = table.rows[top + i];
            measured.visible_moved += visible[i] != std::pair{row.pid, row.creation_time} ? 1 : 0;
        }
        ++measured.refreshes;
        measured.update.push_back(milliseconds{changed - begin}.count());
        measured.list.push_back(milliseconds{listed - changed}.count());
        measured.paint.push_back(milliseconds{painted - listed}.count());
    }

    void refresh()
    {
        auto [observation, missed, error] = pending.take();
        if (error)
        {
            std::rethrow_exception(error);
        }
        if (!observation)
        {
            return;
        }
        const auto now = steady::now();
        const auto time = widen(std::format("{:%T}", std::chrono::floor<std::chrono::seconds>(
                                                         std::chrono::current_zone()->to_local(observation->completed_at))));
        if (number != 0 && observation->number > number + 1)
        {
            const auto count = observation->number - number - 1;
            skipped = std::format(L"  \u2022  Caught up after {} skipped observations", count);
            skipped_at = now;
            record({time, L"Skipped", L"", std::format(L"{} observations. Brief processes may be missing here.", count)});
        }
        number = observation->number;
        if (!observation->outcome)
        {
            health = std::format(L"Failed at {}. The table is out of date.", time);
            table.has_baseline = false;
            return update_status();
        }
        latest = std::move(*observation->outcome);
        const auto& snapshot = *latest;
        health = std::format(L"{} processes  \u2022  {}  \u2022  {}", snapshot.processes.size(), time,
                             snapshot.cause ? L"Degraded: no CPU or memory values" : L"Healthy");
        const bool is_in_use = now - used_at < in_use_time;
        const bool can_move = chosen.moves == movement::live ||
                              (chosen.moves == movement::settled && !is_in_use && now - table.sorted_at >= settle_time);
        std::vector<table_state::change_event> events;
        show_rows([&] { events = table.apply(snapshot, chosen, can_move, missed.failed == 0); });
        for (auto& [is_start, pid, name] : events)
        {
            record({time, is_start ? L"Started" : L"Ended", std::to_wstring(pid), std::move(name)});
        }
        update_status();
    }

    void record(logged_change entry)
    {
        log.push_front(std::move(entry));
        if (log.size() > 500)
        {
            log.pop_back();
        }
        ListView_SetItemCountEx(change_list, static_cast<int>(log.size()), LVSICF_NOSCROLL);
    }

    void update_status()
    {
        const auto now = steady::now();
        auto text = health;
        if (chosen.moves == movement::settled)
        {
            text += now - used_at < in_use_time ? L"  \u2022  Order held while you use the table" : L"";
            text += table.waiting > 0 ? std::format(L"  \u2022  {} new, shown at the next sort", table.waiting) : L"";
        }
        text += now - skipped_at < 5s ? skipped : L"";
        text += lost_selection;
        SetWindowTextW(status, text.c_str());
        const auto per_refresh = [this](std::uint64_t total) {
            return measured.refreshes == 0 ? 0.0 : static_cast<double>(total) / static_cast<double>(measured.refreshes);
        };
        static constexpr std::array names{L"A  Live", L"B  Settled", L"C  Split"};
        SetWindowTextW(bar, std::format(L"PROTOTYPE  {}   |   refresh p95: {:.1f} ms data, {:.1f} ms list, {:.1f} ms paint   |   {:.1f} visible rows change place per refresh",
                                        names[letter - L'A'], percentile(measured.update, 0.95), percentile(measured.list, 0.95),
                                        percentile(measured.paint, 0.95), per_refresh(measured.visible_moved)).c_str());
    }

    static void start_child()
    {
        std::array<wchar_t, 1024> path{};
        GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        auto line = std::format(L"\"{}\" --child", path.data());
        STARTUPINFOW startup{.cb = sizeof(STARTUPINFOW)};
        wil::unique_process_information child;
        THROW_IF_WIN32_BOOL_FALSE(CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &child));
    }
};

// ---------------------------------------------------------------------------------------------- measurements

static std::array<std::atomic<int>, 0x9000> win_events;

static auto process_time() -> milliseconds
{
    FILETIME created{}, exited{}, kernel{}, user{};
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    const auto ticks = [](FILETIME time) { return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32U) | time.dwLowDateTime; };
    return milliseconds{static_cast<double>(ticks(kernel) + ticks(user)) / 10'000};
}

static void run_for(std::chrono::milliseconds length)
{
    const auto end = steady::now() + length;
    while (steady::now() < end)
    {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
}

static void measure(main_window& window, const std::wstring& path)
{
    std::ofstream report{path};
    report << "variant | interval | count change | refreshes | data p50/p95 | list p50/p95 | paint p50/p95 | total max | cpu ms/refresh "
              "| visible moved/refresh | selection moves | count changes | focus | selection | create | destroy | reorder\n";
    window.set_simulated_processes(true);
    run_for(1s); // The first run needs rows to select.
    for (const auto interval : {100ms, 1000ms})
    {
        for (const auto letter : {L'A', L'B', L'C'})
        {
            for (const bool at_tail : {false, true})
            {
                if (path.contains(L"only-A") && letter != L'A')
                {
                    continue;
                }
                if (interval != 100ms && at_tail != variant(letter).counts_at_tail)
                {
                    continue; // The slow runs only show how each variant behaves at its own settings.
                }
                window.choose(letter);
                window.chosen.counts_at_tail = at_tail;
                window.set_interval(interval);
                SetFocus(window.list);
                window.select(12);
                run_for(1s);
                window.measured = {};
                for (auto& event : win_events)
                {
                    event = 0;
                }
                const auto cpu = process_time();
                run_for(interval == 100ms ? 6s : 8s);
                const auto used = process_time() - cpu;
                const auto& m = window.measured;
                double longest = 0;
                for (std::size_t i = 0; i < m.update.size(); ++i)
                {
                    longest = std::max(longest, m.update[i] + m.list[i] + m.paint[i]);
                }
                report << std::format("{} | {} | {} | {} | {:.2f}/{:.2f} | {:.2f}/{:.2f} | {:.2f}/{:.2f} | {:.1f} | {:.1f} | {:.1f} | {} | {} | {} | {} | {} | {} | {}\n",
                                      static_cast<char>(letter), interval, at_tail ? "tail" : "SETITEMCOUNT", m.refreshes,
                                      percentile(m.update, .5), percentile(m.update, .95), percentile(m.list, .5), percentile(m.list, .95),
                                      percentile(m.paint, .5), percentile(m.paint, .95), longest, used.count() / static_cast<double>(m.refreshes),
                                      static_cast<double>(m.visible_moved) / static_cast<double>(m.refreshes), m.selection_moved, m.count_changed,
                                      win_events[EVENT_OBJECT_FOCUS].load(), win_events[EVENT_OBJECT_SELECTION].load(),
                                      win_events[EVENT_OBJECT_CREATE].load(), win_events[EVENT_OBJECT_DESTROY].load(),
                                      win_events[EVENT_OBJECT_REORDER].load());
                report.flush();
            }
        }
    }
}

// The merge, sort and selection rules in one run, without a window.
static auto check_rules() -> bool
{
    const auto process = [](std::uint32_t pid, const char* name, std::optional<std::int64_t> created, std::optional<double> cpu) {
        return observed_process{.row = {.info = {pid, name}, .creation_time = created}, .change = process_change::none, .cpu_usage = cpu};
    };
    auto chosen = variant(L'A');
    table_state table;
    table.apply({.processes = {process(1, "a", 1, 5.0), process(2, "b", 1, std::nullopt), process(3, "c", 1, 9.0)}, .departures = {}, .cause = {}}, chosen, true, true);
    bool is_right = table.rows[0].pid == 3 && table.rows[1].pid == 1 && table.rows[2].pid == 2;
    const auto selected = table.rows[0];
    // PID 3 is reused under the same name: the old process ends and the selection stays on it, not on the new one.
    const auto events = table.apply({.processes = {process(1, "a", 1, 5.0), process(3, "c", 2, 1.0)}, .departures = {}, .cause = {}}, chosen, true, true);
    is_right = is_right && events.size() == 3 && table.rows.size() == 4 && table.rows[table.find(selected)].state == mark::ended;
    // Without creation times, PID and name keep the match.
    const auto kept = table.rows[1];
    table.apply({.processes = {process(1, "a", std::nullopt, std::nullopt)}, .departures = {}, .cause = {}}, chosen, true, true);
    is_right = is_right && table.find(kept) >= 0 && table.rows[table.find(kept)].creation_time == 1;
    table_state degraded;
    degraded.apply({.processes = {process(1, "a", 1, 5.0)}, .departures = {}, .cause = {}}, chosen, true, true);
    degraded.apply({.processes = {process(1, "a", std::nullopt, std::nullopt)}, .departures = {}, .cause = validation_error::truncated_record}, chosen, true, true);
    is_right = is_right && degraded.rows.size() == 1 && degraded.rows[0].state == mark::none;
    const auto recovered = degraded.apply({.processes = {process(1, "a", 2, 5.0)}, .departures = {}, .cause = {}}, chosen, true, true);
    // Waiting arrivals appear once the rows may move.
    auto settled = variant(L'B');
    table_state waiting;
    waiting.apply({.processes = {process(1, "a", 1, 5.0)}, .departures = {}, .cause = {}}, settled, true, true);
    const observed_snapshot two{.processes = {process(1, "a", 1, 5.0), process(2, "b", 1, 1.0)}, .departures = {}, .cause = {}};
    waiting.apply(two, settled, false, true);
    is_right = is_right && waiting.waiting == 1 && waiting.rows.size() == 1;
    waiting.apply(two, settled, true, true);
    return is_right && recovered.size() == 2 && waiting.waiting == 0 && waiting.rows.size() == 2 && waiting.rows[1].state == mark::arrived;
}

static void live_briefly()
{
    std::mt19937 random{GetCurrentProcessId()};
    const auto end = steady::now() + std::chrono::milliseconds{std::uniform_int_distribution{1500, 9000}(random)};
    while (steady::now() < end)
    {
        const auto busy = steady::now() + std::chrono::milliseconds{std::uniform_int_distribution{0, 80}(random)};
        while (steady::now() < busy)
        {
        }
        Sleep(100);
    }
}

auto WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR arguments, int show) -> int
try
{
    const std::wstring_view line{arguments};
    if (line.contains(L"--child"))
    {
        live_briefly();
        return 0;
    }
    if (line.contains(L"--check"))
    {
        return check_rules() ? 0 : 1;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto com = wil::CoInitializeEx(COINIT_APARTMENTTHREADED);
    const INITCOMMONCONTROLSEX controls{.dwSize = sizeof(INITCOMMONCONTROLSEX), .dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    const auto at = line.find(L"--variant=");
    main_window window{at == line.npos ? L'A' : std::clamp(static_cast<wchar_t>(towupper(line[at + 10])), L'A', L'C'), 1s};
    window.create();
    ShowWindow(window.handle, show);
    SetFocus(window.list);
    if (const auto bench = line.find(L"--bench="); bench != line.npos)
    {
        // A thread of its own receives the accessibility events, so counting them does not delay the window.
        std::jthread listener{[](const std::stop_token& stop) {
            const auto hook = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_VALUECHANGE, nullptr,
                                              [](HWINEVENTHOOK, DWORD event, HWND, LONG, LONG, DWORD, DWORD) { ++win_events[event]; },
                                              GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
            while (!stop.stop_requested())
            {
                run_for(50ms);
            }
            UnhookWinEvent(hook);
        }};
        measure(window, std::wstring{line.substr(bench + 8)});
        DestroyWindow(window.handle);
        return 0;
    }
    std::vector<ACCEL> keys{{FVIRTKEY | FCONTROL, L'1', show_a}, {FVIRTKEY | FCONTROL, L'2', show_b}, {FVIRTKEY | FCONTROL, L'3', show_c},
                            {FVIRTKEY | FCONTROL, L'P', simulate_processes}, {FVIRTKEY | FCONTROL, L'D', simulate_fallback},
                            {FVIRTKEY | FCONTROL, L'F', simulate_failure}, {FVIRTKEY | FCONTROL, L'S', simulate_stall}, {FVIRTKEY, VK_F5, sort_now}};
    for (WORD i = 0; i < 6; ++i)
    {
        keys.push_back({FVIRTKEY | FALT, static_cast<WORD>(L'1' + i), static_cast<WORD>(sort_first + i)});
    }
    const wil::unique_haccel accelerators{CreateAcceleratorTableW(keys.data(), static_cast<int>(keys.size()))};
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        if (TranslateAcceleratorW(window.handle, accelerators.get(), &message) == 0 && IsDialogMessageW(window.handle, &message) == FALSE)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    if (window.failure)
    {
        std::rethrow_exception(window.failure);
    }
    return 0;
}
catch (const std::exception& error)
{
    MessageBoxA(nullptr, error.what(), "ProcessScope prototype", MB_ICONERROR);
    return 1;
}
