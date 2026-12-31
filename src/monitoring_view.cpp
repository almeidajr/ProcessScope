#include "monitoring_view.h"
#include "capture_failure.h"
#include "collection.h"
#include "diagnostics.h"
#include "monitoring.h"
#include "snapshot.h"
#include <algorithm>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <format>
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

static auto is_narrator_in(const std::vector<observed_process>& processes) -> bool
{
    return std::ranges::any_of(processes,
                               [](const auto& process) {
                                   return compare_names(process.row.info.executable, "Narrator.exe") ==
                                          std::strong_ordering::equal;
                               },
                               {});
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
    const bool has_cpu_usage =
        std::ranges::any_of(processes, [](const auto& process) { return process.cpu_usage.has_value(); }, {});
    const bool is_first = !last_snapshot.has_value();
    const bool is_screen_reader_running = context.is_screen_reader_flag_set || is_narrator_in(processes);
    const bool is_degraded = observation.outcome->cause.has_value();
    const bool can_mark_unknown = !is_first && !last_snapshot->is_degraded && !is_degraded;
    last_snapshot = {.process_count = processes.size(),
                     .completed_at = observation.completed_at,
                     .is_awaiting_cpu_usage = !has_cpu_usage && !is_degraded,
                     .is_degraded = is_degraded,
                     .is_first = is_first};
    if (is_first)
    {
        table.start(std::move(processes), now);
        last_move = now;
        return is_new_message;
    }
    const bool is_first_sort = table.update(std::move(processes), can_mark_unknown, now);
    if (const bool is_due = is_first_sort || (!is_screen_reader_running && now - last_move >= move_interval);
        is_due && !last_input.has_value())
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

void monitoring_view::move_rows(std::chrono::steady_clock::time_point now)
{
    table.move(now);
    last_move = now;
}

void monitoring_view::sort_by(table_column column, std::chrono::steady_clock::time_point now)
{
    table.sort_by(column, now);
    last_move = now;
}

auto monitoring_view::filter_by(std::string_view text, std::chrono::steady_clock::time_point now)
    -> std::optional<std::string>
{
    if (!table.filter_by(text, now))
    {
        return std::nullopt;
    }
    last_move = now;
    return last_snapshot.transform(
        [this](const auto& snapshot) { return process_count_text(snapshot.process_count) + " processes"; });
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
    return table.sorting();
}

auto monitoring_view::table_name() const -> std::string
{
    return table.name();
}

void monitoring_view::set_position(const table_position& position)
{
    table.set_position(position);
}

auto monitoring_view::row_at(std::size_t index) const -> const table_row&
{
    return table.match_at(index);
}

auto monitoring_view::position() const -> table_position
{
    return table.position();
}

auto monitoring_view::find_name(std::string_view text, std::size_t first) const -> std::optional<std::size_t>
{
    return table.find_name(text, first);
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
    const auto matching = table.matching_process_count();
    return matching.has_value() ? std::format("{} of {}", *matching, all_processes) : std::to_string(all_processes);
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
    if (const auto count = table.waiting_process_count(); count != 0)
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
