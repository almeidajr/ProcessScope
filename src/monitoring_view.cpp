#include "monitoring_view.h"
#include "capture_failure.h"
#include "collection.h"
#include "diagnostics.h"
#include "formatting.h"
#include "monitoring.h"
#include "snapshot.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

static constexpr std::chrono::seconds move_interval{5};
static constexpr std::chrono::seconds skipped_display_time{5};
static constexpr std::chrono::seconds recovery_display_time{5};
static constexpr std::chrono::seconds hold_time{3};
static constexpr std::chrono::seconds mark_time{3};

static auto mark_text(process_mark mark) -> std::string_view
{
    using enum process_mark;
    switch (mark)
    {
    case none:
        return "";
    case arrived:
        return " (new)";
    case unknown_continuity:
        return " (may have restarted)";
    case ended:
        return " (ended)";
    }
    std::unreachable();
}

static void write_cells(table_row& row)
{
    const auto& [info, memory, creation_time, user_time, kernel_time] = row.process.row;
    const auto working_set = memory.transform([](const auto& sizes) { return sizes.working_set; });
    const auto private_bytes = memory.transform([](const auto& sizes) { return sizes.private_bytes; });
    // In the order of table_column.
    row.cells = {escaped_name(info.executable).append(mark_text(row.mark)), std::to_string(info.pid),
                 cpu_usage_text(row.process.cpu_usage), memory_text(working_set), memory_text(private_bytes)};
    if (row.mark == process_mark::ended)
    {
        std::ranges::fill(row.cells | std::views::drop(std::to_underlying(table_column::cpu_usage)), "");
    }
}

static void end_row(table_row& row, std::chrono::steady_clock::time_point now)
{
    row.mark = process_mark::ended;
    row.marked_at = now;
    row.process.cpu_usage.reset();
    row.process.row.memory.reset();
    write_cells(row);
}

// For processes with the same PID.
static auto is_same_process(const process_row& before, const process_row& now) -> bool
{
    return before.creation_time.has_value() && now.creation_time.has_value()
               ? before.creation_time == now.creation_time
               : before.info.executable == now.info.executable;
}

static auto fold_case(char character) -> unsigned char
{
    const bool is_upper = character >= 'A' && character <= 'Z';
    return static_cast<unsigned char>(is_upper ? character - 'A' + 'a' : character);
}

static auto compare_names(std::string_view left, std::string_view right) -> std::strong_ordering
{
    return std::lexicographical_compare_three_way(
        left.begin(), left.end(), right.begin(), right.end(),
        [](char one, char other) { return fold_case(one) <=> fold_case(other); });
}

static auto is_narrator_in(const std::vector<observed_process>& processes) -> bool
{
    return std::ranges::any_of(processes,
                               [](const auto& process) {
                                   return compare_names(process.row.info.executable, "Narrator.exe") ==
                                          std::strong_ordering::equal;
                               },
                               {});
}

static auto number_in(table_column column, const observed_process& process) -> std::optional<double>
{
    using enum table_column;
    const auto& memory = process.row.memory;
    switch (column)
    {
    case name:
        // Names are always available, and compared as text.
        return 0;
    case pid:
        return process.row.info.pid;
    case cpu_usage:
        return process.cpu_usage;
    case working_set:
        return memory.transform([](const auto& sizes) { return static_cast<double>(sizes.working_set); });
    case private_bytes:
        return memory.transform([](const auto& sizes) { return static_cast<double>(sizes.private_bytes); });
    }
    std::unreachable();
}

static auto is_before(const table_row& left, const table_row& right, const table_sorting& sorting) -> bool
{
    const auto& [column, is_descending] = sorting;
    const auto& before = left.process.row.info;
    const auto& after = right.process.row.info;
    const auto names = compare_names(before.executable, after.executable);
    if (column == table_column::name && names != std::strong_ordering::equal)
    {
        return is_descending ? names > 0 : names < 0;
    }
    // Values that look equal are ties.
    if (const auto shown = std::to_underlying(column);
        column != table_column::name && left.cells.at(shown) != right.cells.at(shown))
    {
        const auto one = number_in(column, left.process);
        const auto other = number_in(column, right.process);
        if (one.has_value() != other.has_value())
        {
            return one.has_value();
        }
        // Both can be unavailable, because an ended row says so in another way.
        if (one.has_value())
        {
            return is_descending ? one > other : one < other;
        }
    }
    if (names != std::strong_ordering::equal)
    {
        return names < 0;
    }
    if (before.pid != after.pid)
    {
        return before.pid < after.pid;
    }
    return left.mark == process_mark::ended && right.mark != process_mark::ended;
}

static void sort_rows(std::vector<table_row>& rows, const table_sorting& sorting)
{
    std::ranges::stable_sort(
        rows, [&sorting](const auto& left, const auto& right) { return is_before(left, right, sorting); }, {});
}

// Marks have no timer: their time is over at the first snapshot after it.
static auto is_mark_over(const table_row& row, std::chrono::steady_clock::time_point last_shown) -> bool
{
    return last_shown - row.marked_at >= mark_time;
}

static auto is_match(const observed_process& process, std::string_view filter) -> bool
{
    const auto& [pid, executable] = process.row.info;
    return std::ranges::contains_subrange(executable, filter, {}, &fold_case, &fold_case) ||
           std::to_string(pid).starts_with(filter);
}

static auto count_matches(const std::multimap<std::uint32_t, observed_process>& processes, std::string_view filter)
    -> std::ptrdiff_t
{
    return std::ranges::count_if(processes | std::views::values,
                                 [filter](const auto& process) { return is_match(process, filter); }, {});
}

static auto problem_in(const monitoring_observation& observation) -> std::optional<monitoring_problem>
{
    if (!observation.outcome)
    {
        return observation.outcome.error();
    }
    return observation.outcome->cause;
}

static auto local_time(const std::chrono::time_zone& zone, std::chrono::system_clock::time_point time) -> std::string
{
    return std::format("{:%T}", zone.to_local(std::chrono::floor<std::chrono::seconds>(time)));
}

monitoring_view::monitoring_view(const std::chrono::time_zone& local_zone) : zone{&local_zone} {}

auto monitoring_view::observe(monitoring_observation observation, observation_context context,
                              std::chrono::steady_clock::time_point now) -> bool
{
    count_skipped(observation.number, now);
    release_rows(now);
    const bool is_new_message = update_message(problem_in(observation), context.has_problem, now);
    if (!observation.outcome)
    {
        if (last_snapshot)
        {
            // The next snapshot after a failure has no CPU Usage either.
            last_snapshot->is_awaiting_cpu_usage = false;
        }
        return is_new_message;
    }
    auto& processes = observation.outcome->processes;
    const auto has_values_in = [&processes](table_column column) {
        return std::ranges::any_of(
            processes, [column](const auto& process) { return number_in(column, process).has_value(); }, {});
    };
    const bool is_first = !last_snapshot.has_value();
    const bool is_first_sort = !was_sorted && has_values_in(current_sorting.column);
    const bool is_screen_reader_running = context.is_screen_reader_flag_set || is_narrator_in(processes);
    const bool is_degraded = observation.outcome->cause.has_value();
    const bool can_mark_unknown = !is_first && !last_snapshot->is_degraded && !is_degraded;
    last_snapshot = {.process_count = processes.size(),
                     .completed_at = observation.completed_at,
                     .is_awaiting_cpu_usage = !has_values_in(table_column::cpu_usage) && !is_degraded,
                     .is_degraded = is_degraded,
                     .is_first = is_first};
    last_shown = now;
    update_values(std::move(processes), can_mark_unknown);
    if (is_first)
    {
        add_waiting(process_mark::none, now);
        // The first snapshot has no CPU Usage, so this usually sorts by name.
        sort_rows(shown, current_sorting);
    }
    if (const bool is_due = is_first_sort || (!is_screen_reader_running && now - last_move >= move_interval);
        is_first || (is_due && !last_input.has_value()))
    {
        move_rows(now);
    }
    return is_new_message;
}

auto monitoring_view::update_message(const std::optional<monitoring_problem>& problem, bool has_problem,
                                     std::chrono::steady_clock::time_point now) -> bool
{
    const bool was_problem_shown = shown_problem.has_value();
    const bool is_changed = shown_problem != problem;
    shown_problem = problem;
    if (problem.has_value())
    {
        if (is_changed)
        {
            current_message = describe(*problem);
        }
        return is_changed;
    }
    if (was_problem_shown || has_problem)
    {
        current_message = {.kind = message_kind::recovered,
                           .text = was_problem_shown
                                       ? "Monitoring has recovered."
                                       : "Some captures failed or were incomplete. Monitoring has recovered."};
        recovered_at = now;
        return true;
    }
    if (now - recovered_at >= recovery_display_time)
    {
        current_message.reset();
    }
    return false;
}

auto monitoring_view::describe(const monitoring_problem& problem) const -> monitoring_message
{
    if (const auto* const cause = std::get_if<capture_failure>(&problem))
    {
        return {.kind = message_kind::degraded,
                .text =
                    std::format("CPU Usage and memory are unavailable. Cause: {}", describe_capture_failure(*cause))};
    }
    const auto& [native, fallback] = std::get<collection_failure>(problem);
    return {.kind = message_kind::failed,
            .text = std::format("Could not read the process list. {}Causes: {}; {}",
                                last_snapshot ? table_time_text() : "There is nothing to show yet. ",
                                describe_capture_failure(native), describe_capture_failure(fallback))};
}

auto monitoring_view::table_time_text() const -> std::string
{
    return last_snapshot
               ? std::format("The table shows processes from {}. ", local_time(*zone, last_snapshot->completed_at))
               : "";
}

void monitoring_view::stop(std::string_view cause)
{
    state = monitoring_state::stopped;
    // No longer on display, so it is new again if it lasts.
    shown_problem.reset();
    current_message = {.kind = message_kind::stopped,
                       .text =
                           std::format("Monitoring has stopped because of an error. Resume to try again. {}Cause: {}",
                                       table_time_text(), cause)};
    forget_session();
}

auto monitoring_view::pause_or_resume(std::chrono::steady_clock::time_point now) -> session_change
{
    using enum monitoring_state;
    const bool was_running = state == running;
    state = was_running ? paused : running;
    if (!shown_problem.has_value())
    {
        // Only a recovery or a stop can still be shown.
        current_message.reset();
    }
    forget_session();
    release_rows(now);
    return was_running ? session_change::end : session_change::start;
}

auto monitoring_view::choose_interval(std::size_t choice) -> session_change
{
    if (std::exchange(interval_index, choice) == choice || state != monitoring_state::running)
    {
        return session_change::none;
    }
    forget_session();
    return session_change::start;
}

// Observation numbers start again with each session, and its first observation has no CPU Usage.
void monitoring_view::forget_session()
{
    last_number = 0;
    skipped.reset();
    if (last_snapshot)
    {
        last_snapshot->is_awaiting_cpu_usage = false;
    }
}

void monitoring_view::release_rows(std::chrono::steady_clock::time_point now)
{
    if (!is_menu_open && last_input.has_value() && now - *last_input >= hold_time)
    {
        last_input.reset();
    }
}

void monitoring_view::count_skipped(std::uint64_t number, std::chrono::steady_clock::time_point now)
{
    if (number > last_number + 1)
    {
        skipped = {.count = number - last_number - 1, .noticed_at = now};
    }
    else if (skipped && now - skipped->noticed_at >= skipped_display_time)
    {
        skipped.reset();
    }
    last_number = number;
}

void monitoring_view::update_values(std::vector<observed_process> processes, bool can_mark_unknown)
{
    waiting.clear();
    for (auto& process : processes)
    {
        waiting.emplace(process.row.info.pid, std::move(process));
    }
    for (auto& row : shown)
    {
        update_row(row, can_mark_unknown);
    }
}

void monitoring_view::update_row(table_row& row, bool can_mark_unknown)
{
    if (row.mark == process_mark::ended)
    {
        return;
    }
    const auto [first, last] = waiting.equal_range(row.process.row.info.pid);
    const auto match = std::find_if(
        first, last, [&row](const auto& entry) { return is_same_process(row.process.row, entry.second.row); });
    if (match == last)
    {
        end_row(row, last_shown);
        return;
    }
    auto& process = match->second;
    // PID 0 is the idle time of the processors, which cannot restart.
    const bool is_unknown = can_mark_unknown && process.row.info.pid != 0 &&
                            !(row.process.row.creation_time.has_value() && process.row.creation_time.has_value());
    if (!process.row.creation_time.has_value())
    {
        // Kept to check, after a degraded capture, whether this is still the same process.
        process.row.creation_time = row.process.row.creation_time;
    }
    row.process = std::move(process);
    if (is_mark_over(row, last_shown))
    {
        row.mark = process_mark::none;
    }
    // A new process stays new, even if it has restarted since.
    if (is_unknown && row.mark != process_mark::arrived)
    {
        row.mark = process_mark::unknown_continuity;
        row.marked_at = last_shown;
    }
    write_cells(row);
    waiting.erase(match);
}

void monitoring_view::add_waiting(process_mark mark, std::chrono::steady_clock::time_point now)
{
    for (auto& [pid, process] : waiting)
    {
        table_row row{.process = std::move(process), .cells = {}, .mark = mark, .marked_at = now};
        write_cells(row);
        shown.push_back(std::move(row));
    }
    waiting.clear();
}

void monitoring_view::move_rows(std::chrono::steady_clock::time_point now)
{
    const auto focused = position().focused;
    std::erase_if(shown,
                  [this](const auto& row) { return row.mark == process_mark::ended && is_mark_over(row, last_shown); });
    add_waiting(process_mark::arrived, now);
    if (std::ranges::any_of(
            shown, [this](const auto& row) { return number_in(current_sorting.column, row.process).has_value(); }, {}))
    {
        sort_rows(shown, current_sorting);
        was_sorted = true;
    }
    find_matches();
    if (focused.has_value() && !position().focused.has_value() && !matching.empty())
    {
        // Without a focused row, the arrow keys would start again at the top.
        shown.at(matching.at(std::min(*focused, matching.size() - 1))).is_focused = true;
    }
    last_move = now;
}

void monitoring_view::sort_by(table_column column, std::chrono::steady_clock::time_point now)
{
    current_sorting = {.column = column,
                       .is_descending = column == current_sorting.column && !current_sorting.is_descending};
    was_sorted = false;
    move_rows(now);
    if (!was_sorted)
    {
        sort_rows(shown, current_sorting);
        find_matches();
    }
}

auto monitoring_view::filter_by(std::string_view text, std::chrono::steady_clock::time_point now)
    -> std::optional<std::string>
{
    while (text.starts_with(' '))
    {
        text.remove_prefix(1);
    }
    while (text.ends_with(' '))
    {
        text.remove_suffix(1);
    }
    if (text == filter)
    {
        return std::nullopt;
    }
    filter = text;
    move_rows(now);
    return last_snapshot.transform(
        [this](const auto& snapshot) { return process_count_text(snapshot.process_count) + " processes"; });
}

void monitoring_view::find_matches()
{
    matching.clear();
    for (std::size_t index = 0; index < shown.size(); ++index)
    {
        if (auto& row = shown.at(index); is_match(row.process, filter))
        {
            matching.push_back(index);
        }
        else
        {
            row.is_selected = false;
            row.is_focused = false;
        }
    }
}

void monitoring_view::hold_rows(std::chrono::steady_clock::time_point now)
{
    last_input = now;
}

void monitoring_view::set_menu_open(bool is_open, std::chrono::steady_clock::time_point now)
{
    is_menu_open = is_open;
    last_input = now;
}

auto monitoring_view::sorting() const -> const table_sorting&
{
    return current_sorting;
}

auto monitoring_view::table_name() const -> std::string
{
    return std::format("Processes{}, sorted by {}, {}",
                       filter.empty() ? "" : std::format(" filtered by \"{}\"", filter),
                       table_headings.at(std::to_underlying(current_sorting.column)).text,
                       current_sorting.is_descending ? "descending" : "ascending");
}

void monitoring_view::set_position(table_position position)
{
    for (std::size_t index = 0; index < matching.size(); ++index)
    {
        auto& row = shown.at(matching.at(index));
        row.is_selected = position.selected == index;
        row.is_focused = position.focused == index;
    }
}

auto monitoring_view::row_at(std::size_t index) const -> const table_row&
{
    return shown.at(matching.at(index));
}

auto monitoring_view::position() const -> table_position
{
    table_position result;
    for (std::size_t index = 0; index < matching.size(); ++index)
    {
        const auto& row = row_at(index);
        if (row.is_selected)
        {
            result.selected = index;
        }
        if (row.is_focused)
        {
            result.focused = index;
        }
    }
    return result;
}

auto monitoring_view::find_name(std::string_view text, std::size_t first) const -> std::optional<std::size_t>
{
    for (std::size_t offset = 0; offset < matching.size(); ++offset)
    {
        const auto index = (first + offset) % matching.size();
        const std::string_view name = row_at(index).process.row.info.executable;
        if (compare_names(name.substr(0, text.size()), text) == std::strong_ordering::equal)
        {
            return index;
        }
    }
    return std::nullopt;
}

auto monitoring_view::copied_text() const -> std::optional<std::string>
{
    const auto selected = position().selected;
    return selected.transform(
        [this](auto row) { return row_at(row).cells | std::views::join_with('\t') | std::ranges::to<std::string>(); });
}

auto monitoring_view::message() const -> const std::optional<monitoring_message>&
{
    return current_message;
}

auto monitoring_view::process_count_text(std::size_t all_processes) const -> std::string
{
    if (filter.empty())
    {
        return std::to_string(all_processes);
    }
    const auto count =
        std::ranges::count_if(rows(), [](const auto& row) { return row.mark != process_mark::ended; }, {}) +
        count_matches(waiting, filter);
    return std::format("{} of {}", count, all_processes);
}

auto monitoring_view::status_text() const -> std::string
{
    using enum monitoring_state;
    if (!last_snapshot)
    {
        if (state == running)
        {
            return "Reading processes\u{2026}";
        }
        return state == paused ? "Paused" : "Stopped";
    }
    auto text = std::format("Processes: {}  \u{2022}  Updated: {}", process_count_text(last_snapshot->process_count),
                            local_time(*zone, last_snapshot->completed_at));
    if (last_snapshot->is_awaiting_cpu_usage)
    {
        text += "  \u{2022}  CPU Usage appears after the next observation";
    }
    if (const auto count = count_matches(waiting, filter); count != 0)
    {
        text += std::format("  \u{2022}  New processes waiting: {}", count);
    }
    if (last_snapshot->is_degraded && !last_snapshot->is_first)
    {
        text += "  \u{2022}  Processes may have restarted";
    }
    // While monitoring is paused or stopped, no row moves by itself.
    if (last_input.has_value() && state == running)
    {
        text += "  \u{2022}  Order held while you use the table";
    }
    if (skipped)
    {
        text += std::format("  \u{2022}  Skipped observations: {}", skipped->count);
    }
    if (state == paused)
    {
        text += "  \u{2022}  Paused";
    }
    return text;
}

auto monitoring_view::title() const -> std::string
{
    using enum monitoring_state;
    if (state == stopped)
    {
        return "Stopped - ProcessScope";
    }
    if (state == paused)
    {
        return "Paused - ProcessScope";
    }
    if (shown_problem.has_value())
    {
        return std::holds_alternative<collection_failure>(*shown_problem) ? "Failed - ProcessScope"
                                                                          : "Degraded - ProcessScope";
    }
    return "ProcessScope";
}

auto monitoring_view::pause_command_text() const -> std::string
{
    return state == monitoring_state::running ? "Pause" : "Resume";
}

auto monitoring_view::interval_command_text() const -> std::string
{
    return std::format("Interval: {}", interval_choices.at(interval_index).text);
}

auto monitoring_view::chosen_interval() const -> std::size_t
{
    return interval_index;
}
