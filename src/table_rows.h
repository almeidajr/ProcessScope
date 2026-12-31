#pragma once
#include "snapshot.h"
#include <array>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

// The columns in the order shown.
enum class table_column : std::uint8_t
{
    name,
    pid,
    cpu_usage,
    working_set,
    private_bytes
};

struct column_heading
{
    std::string_view text;
    bool is_right_aligned;
};

inline constexpr std::array table_headings{
    column_heading{.text = "Name", .is_right_aligned = false},
    column_heading{.text = "PID", .is_right_aligned = false},
    column_heading{.text = "CPU", .is_right_aligned = true},
    column_heading{.text = "Working Set (MiB)", .is_right_aligned = true},
    column_heading{.text = "Private Bytes (MiB)", .is_right_aligned = true},
};

struct table_sorting
{
    table_column column;
    bool is_descending;
};

// What changed since the table last showed a process.
enum class process_mark : std::uint8_t
{
    none,
    arrived,
    unknown_continuity,
    ended
};

struct table_row
{
    // Without measurements once it has ended.
    observed_process process;
    // Indexed by table_column.
    std::array<std::string, table_headings.size()> cells;
    process_mark mark = process_mark::none;
    std::chrono::steady_clock::time_point marked_at;
    bool is_selected = false;
    bool is_focused = false;
};

// Indexes of the rows that match the filter.
struct table_position
{
    std::optional<std::size_t> selected;
    std::optional<std::size_t> focused;
};

// Ignores the case of A to Z.
auto compare_names(std::string_view left, std::string_view right) -> std::strong_ordering;

// The rows of the table and the processes that wait to join them. Belongs to monitoring_view, which decides when rows
// may move.
class table_rows
{
  public:
    // Shows the first snapshot.
    void start(std::vector<observed_process> processes, std::chrono::steady_clock::time_point now);
    // Brings the rows up to date without moving them. New processes wait. Only two normal snapshots can tell for each
    // process whether its continuity is unknown. Returns whether the rows can now be sorted for the first time by
    // values of the current column.
    auto update(std::vector<observed_process> processes, bool can_mark_unknown,
                std::chrono::steady_clock::time_point now) -> bool;
    // Adds the waiting processes, removes the ended ones whose mark is over, and sorts.
    void move(std::chrono::steady_clock::time_point now);

    // These two also move the rows.
    // Choosing the current column again reverses the direction.
    void sort_by(table_column column, std::chrono::steady_clock::time_point now);
    // Returns false, and does nothing, for the same filter.
    auto filter_by(std::string_view text, std::chrono::steady_clock::time_point now) -> bool;

    // The selection and focus stay with their processes when rows move.
    void set_position(const table_position& position);

    [[nodiscard]] auto sorting() const -> const table_sorting&;
    // For screen readers.
    [[nodiscard]] auto name() const -> std::string;
    // Only those that match the filter.
    [[nodiscard]] auto matches() const
    {
        return matching |
               std::views::transform([this](std::size_t index) -> const table_row& { return shown.at(index); });
    }
    [[nodiscard]] auto match_at(std::size_t index) const -> const table_row&;
    [[nodiscard]] auto position() const -> table_position;
    // The first match, from the given one and around the end, whose original name starts with the text.
    [[nodiscard]] auto find_name(std::string_view text, std::size_t first) const -> std::optional<std::size_t>;
    // Those of the latest snapshot that match the filter, shown or waiting. Empty without a filter.
    [[nodiscard]] auto matching_process_count() const -> std::optional<std::size_t>;
    // Only those that match the filter.
    [[nodiscard]] auto waiting_process_count() const -> std::size_t;

  private:
    void replace_waiting(std::vector<observed_process> processes);
    void update_row(table_row& row, bool can_mark_unknown);
    void add_waiting(process_mark mark, std::chrono::steady_clock::time_point now);
    // Belongs after every change to the rows or their order.
    void find_matches();

    // Without spaces at its ends.
    std::string filter;
    // Also has the rows that do not match, so that they are up to date when the filter changes.
    std::vector<table_row> shown;
    // Indexes of the shown rows.
    std::vector<std::size_t> matching;
    // Processes by PID that join the table when the rows next move.
    std::multimap<std::uint32_t, observed_process> waiting;
    table_sorting current_sorting{.column = table_column::cpu_usage, .is_descending = true};
    // By values of the current column.
    bool was_sorted = false;
    std::chrono::steady_clock::time_point last_update;
};
