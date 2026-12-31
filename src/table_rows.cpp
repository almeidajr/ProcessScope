#include "table_rows.h"
#include "formatting.h"
#include "snapshot.h"
#include <algorithm>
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
#include <vector>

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

auto compare_names(std::string_view left, std::string_view right) -> std::strong_ordering
{
    return std::lexicographical_compare_three_way(
        left.begin(), left.end(), right.begin(), right.end(),
        [](char one, char other) { return fold_case(one) <=> fold_case(other); });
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

void table_rows::start(std::vector<observed_process> processes, std::chrono::steady_clock::time_point now)
{
    last_update = now;
    replace_waiting(std::move(processes));
    add_waiting(process_mark::none, now);
    // The first snapshot has no CPU Usage, so this usually sorts by name.
    sort_rows(shown, current_sorting);
    move(now);
}

auto table_rows::update(std::vector<observed_process> processes, bool can_mark_unknown,
                        std::chrono::steady_clock::time_point now) -> bool
{
    const bool is_first_sort =
        !was_sorted && std::ranges::any_of(processes,
                                           [column = current_sorting.column](const auto& process) {
                                               return number_in(column, process).has_value();
                                           },
                                           {});
    last_update = now;
    replace_waiting(std::move(processes));
    for (auto& row : shown)
    {
        update_row(row, can_mark_unknown);
    }
    return is_first_sort;
}

void table_rows::replace_waiting(std::vector<observed_process> processes)
{
    waiting.clear();
    for (auto& process : processes)
    {
        waiting.emplace(process.row.info.pid, std::move(process));
    }
}

void table_rows::update_row(table_row& row, bool can_mark_unknown)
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
        end_row(row, last_update);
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
    if (is_mark_over(row, last_update))
    {
        row.mark = process_mark::none;
    }
    // A new process stays new, even if it has restarted since.
    if (is_unknown && row.mark != process_mark::arrived)
    {
        row.mark = process_mark::unknown_continuity;
        row.marked_at = last_update;
    }
    write_cells(row);
    waiting.erase(match);
}

void table_rows::add_waiting(process_mark mark, std::chrono::steady_clock::time_point now)
{
    for (auto& [pid, process] : waiting)
    {
        table_row row{.process = std::move(process), .cells = {}, .mark = mark, .marked_at = now};
        write_cells(row);
        shown.push_back(std::move(row));
    }
    waiting.clear();
}

void table_rows::move(std::chrono::steady_clock::time_point now)
{
    const auto focused = position().focused;
    std::erase_if(
        shown, [this](const auto& row) { return row.mark == process_mark::ended && is_mark_over(row, last_update); });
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
}

void table_rows::sort_by(table_column column, std::chrono::steady_clock::time_point now)
{
    current_sorting = {.column = column,
                       .is_descending = column == current_sorting.column && !current_sorting.is_descending};
    was_sorted = false;
    move(now);
    if (!was_sorted)
    {
        sort_rows(shown, current_sorting);
        find_matches();
    }
}

auto table_rows::filter_by(std::string_view text, std::chrono::steady_clock::time_point now) -> bool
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
        return false;
    }
    filter = text;
    move(now);
    return true;
}

void table_rows::find_matches()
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

auto table_rows::sorting() const -> const table_sorting&
{
    return current_sorting;
}

auto table_rows::name() const -> std::string
{
    return std::format("Processes{}, sorted by {}, {}",
                       filter.empty() ? "" : std::format(" filtered by \"{}\"", filter),
                       table_headings.at(std::to_underlying(current_sorting.column)).text,
                       current_sorting.is_descending ? "descending" : "ascending");
}

void table_rows::set_position(const table_position& position)
{
    for (std::size_t index = 0; index < matching.size(); ++index)
    {
        auto& row = shown.at(matching.at(index));
        row.is_selected = position.selected == index;
        row.is_focused = position.focused == index;
    }
}

auto table_rows::match_at(std::size_t index) const -> const table_row&
{
    return shown.at(matching.at(index));
}

auto table_rows::position() const -> table_position
{
    table_position result;
    for (std::size_t index = 0; index < matching.size(); ++index)
    {
        const auto& row = match_at(index);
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

auto table_rows::find_name(std::string_view text, std::size_t first) const -> std::optional<std::size_t>
{
    for (std::size_t offset = 0; offset < matching.size(); ++offset)
    {
        const auto index = (first + offset) % matching.size();
        const std::string_view name = match_at(index).process.row.info.executable;
        if (compare_names(name.substr(0, text.size()), text) == std::strong_ordering::equal)
        {
            return index;
        }
    }
    return std::nullopt;
}

auto table_rows::matching_process_count() const -> std::optional<std::size_t>
{
    if (filter.empty())
    {
        return std::nullopt;
    }
    const auto count =
        std::ranges::count_if(matches(), [](const auto& row) { return row.mark != process_mark::ended; }, {});
    return static_cast<std::size_t>(count) + waiting_process_count();
}

auto table_rows::waiting_process_count() const -> std::size_t
{
    return static_cast<std::size_t>(count_matches(waiting, filter));
}
