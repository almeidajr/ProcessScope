#include "monitoring_view.h"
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
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

static constexpr std::chrono::seconds move_interval{5};
static constexpr std::chrono::seconds skipped_display_time{5};

static auto make_row(observed_process process) -> table_row
{
    const auto& [info, memory, creation_time, user_time, kernel_time] = process.row;
    const auto working_set = memory.transform([](const auto& sizes) { return sizes.working_set; });
    const auto private_bytes = memory.transform([](const auto& sizes) { return sizes.private_bytes; });
    // In the order of table_column.
    std::array cells{escaped_name(info.executable), std::to_string(info.pid), cpu_usage_text(process.cpu_usage),
                     memory_text(working_set), memory_text(private_bytes)};
    return {.process = std::move(process), .cells = std::move(cells)};
}

static void end_row(table_row& row)
{
    row.has_ended = true;
    std::ranges::fill(row.cells | std::views::drop(std::to_underlying(table_column::cpu_usage)), "");
}

// For processes with the same PID.
static auto is_same_process(const process_row& before, const process_row& now) -> bool
{
    return before.creation_time.has_value() && now.creation_time.has_value()
               ? before.creation_time == now.creation_time
               : before.info.executable == now.info.executable;
}

static auto compare_names(std::string_view left, std::string_view right) -> std::strong_ordering
{
    const auto fold = [](char character) {
        const bool is_upper = character >= 'A' && character <= 'Z';
        return static_cast<unsigned char>(is_upper ? character - 'A' + 'a' : character);
    };
    return std::lexicographical_compare_three_way(left.begin(), left.end(), right.begin(), right.end(),
                                                  [&fold](char one, char other) { return fold(one) <=> fold(other); });
}

static auto has_cpu_usage(const table_row& row) -> bool
{
    return row.process.cpu_usage.has_value();
}

static auto is_before(const table_row& left, const table_row& right) -> bool
{
    constexpr auto cpu_usage = std::to_underlying(table_column::cpu_usage);
    // Values that look equal are ties.
    if (left.cells.at(cpu_usage) != right.cells.at(cpu_usage))
    {
        // An unavailable value is lower than any other.
        return left.process.cpu_usage > right.process.cpu_usage;
    }
    const auto& before = left.process.row.info;
    const auto& after = right.process.row.info;
    const auto names = compare_names(before.executable, after.executable);
    return names == std::strong_ordering::equal ? before.pid < after.pid : names < 0;
}

monitoring_view::monitoring_view(const std::chrono::time_zone& local_zone) : zone{&local_zone} {}

void monitoring_view::observe(monitoring_observation observation, std::chrono::steady_clock::time_point now)
{
    count_skipped(observation.number, now);
    if (!observation.outcome)
    {
        return;
    }
    auto& processes = observation.outcome->processes;
    const bool can_sort =
        std::ranges::any_of(processes, [](const auto& process) { return process.cpu_usage.has_value(); }, {});
    last_snapshot = {.process_count = processes.size(),
                     .completed_at = observation.completed_at,
                     .is_awaiting_cpu_usage = !can_sort && !observation.outcome->cause};
    update_values(std::move(processes));
    if (const bool is_first_sort = can_sort && !was_sorted;
        !last_move || is_first_sort || now - *last_move >= move_interval)
    {
        move_rows(now);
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

void monitoring_view::update_values(std::vector<observed_process> processes)
{
    waiting.clear();
    for (auto& process : processes)
    {
        waiting.emplace(process.row.info.pid, std::move(process));
    }
    for (auto& row : shown)
    {
        update_row(row);
    }
}

void monitoring_view::update_row(table_row& row)
{
    if (row.has_ended)
    {
        return;
    }
    const auto [first, last] = waiting.equal_range(row.process.row.info.pid);
    const auto match = std::find_if(
        first, last, [&row](const auto& entry) { return is_same_process(row.process.row, entry.second.row); });
    if (match == last)
    {
        end_row(row);
        return;
    }
    auto& process = match->second;
    if (!process.row.creation_time)
    {
        // Kept to check, after a degraded capture, whether this is still the same process.
        process.row.creation_time = row.process.row.creation_time;
    }
    auto updated = make_row(std::move(process));
    row.process = std::move(updated.process);
    row.cells = std::move(updated.cells);
    waiting.erase(match);
}

void monitoring_view::move_rows(std::chrono::steady_clock::time_point now)
{
    const auto focused = position().focused;
    std::erase_if(shown, [](const auto& row) { return row.has_ended; });
    for (auto& [pid, process] : waiting)
    {
        shown.push_back(make_row(std::move(process)));
    }
    waiting.clear();
    if (std::ranges::any_of(shown, &has_cpu_usage, {}))
    {
        std::ranges::stable_sort(shown, &is_before, {});
        was_sorted = true;
    }
    if (focused && !position().focused && !shown.empty())
    {
        // Without a focused row, the arrow keys would start again at the top.
        shown.at(std::min(*focused, shown.size() - 1)).is_focused = true;
    }
    last_move = now;
}

void monitoring_view::set_position(table_position position)
{
    for (std::size_t index = 0; index < shown.size(); ++index)
    {
        auto& row = shown.at(index);
        row.is_selected = position.selected == index;
        row.is_focused = position.focused == index;
    }
}

auto monitoring_view::rows() const -> const std::vector<table_row>&
{
    return shown;
}

auto monitoring_view::position() const -> table_position
{
    const auto index_of = [this](bool table_row::* mark) -> std::optional<std::size_t> {
        const auto found = std::ranges::find(shown, true, mark);
        return found == shown.end() ? std::nullopt : std::optional{static_cast<std::size_t>(found - shown.begin())};
    };
    return {.selected = index_of(&table_row::is_selected), .focused = index_of(&table_row::is_focused)};
}

auto monitoring_view::find_name(std::string_view text, std::size_t first) const -> std::optional<std::size_t>
{
    for (std::size_t offset = 0; offset < shown.size(); ++offset)
    {
        const auto index = (first + offset) % shown.size();
        const std::string_view name = shown.at(index).process.row.info.executable;
        if (compare_names(name.substr(0, text.size()), text) == std::strong_ordering::equal)
        {
            return index;
        }
    }
    return std::nullopt;
}

auto monitoring_view::status_text() const -> std::string
{
    if (!last_snapshot)
    {
        return "Reading processes\u2026";
    }
    const auto completed = zone->to_local(std::chrono::floor<std::chrono::seconds>(last_snapshot->completed_at));
    auto text = std::format("Processes: {}  \u2022  Updated: {:%T}", last_snapshot->process_count, completed);
    if (last_snapshot->is_awaiting_cpu_usage)
    {
        text += "  \u2022  CPU Usage appears after the next observation";
    }
    if (skipped)
    {
        text += std::format("  \u2022  Skipped observations: {}", skipped->count);
    }
    return text;
}
