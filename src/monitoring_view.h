#pragma once
#include "monitoring.h"
#include "snapshot.h"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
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

struct table_row
{
    observed_process process;
    // Indexed by table_column.
    std::array<std::string, table_headings.size()> cells;
    // A process that ended keeps its row until the rows move.
    bool has_ended = false;
    bool is_selected = false;
    bool is_focused = false;
};

// Where the user is in the table, as row indexes.
struct table_position
{
    std::optional<std::size_t> selected;
    std::optional<std::size_t> focused;
};

// Decides everything the window shows. All text is UTF-8.
class monitoring_view
{
  public:
    // The zone is for the times shown.
    explicit monitoring_view(const std::chrono::time_zone& local_zone);

    void observe(monitoring_observation observation, std::chrono::steady_clock::time_point now);

    // Choosing the current column again reverses the direction.
    void sort_by(table_column column, std::chrono::steady_clock::time_point now);
    // Also adds the waiting processes. Works even while the rows are held.
    void move_rows(std::chrono::steady_clock::time_point now);
    // For mouse or keyboard input in the table. Returns whether this changes the status line.
    auto hold_rows(std::chrono::steady_clock::time_point now) -> bool;
    // The selection and focus stay with their processes when rows move.
    void set_position(table_position position);

    [[nodiscard]] auto sorting() const -> const table_sorting&;
    // For screen readers.
    [[nodiscard]] auto table_name() const -> std::string;
    [[nodiscard]] auto rows() const -> const std::vector<table_row>&;
    [[nodiscard]] auto position() const -> table_position;
    // The first row, from the given one and around the end, whose original name starts with the text.
    [[nodiscard]] auto find_name(std::string_view text, std::size_t first) const -> std::optional<std::size_t>;
    [[nodiscard]] auto status_text() const -> std::string;

  private:
    struct snapshot_summary
    {
        std::size_t process_count;
        std::chrono::system_clock::time_point completed_at;
        bool is_awaiting_cpu_usage;
    };

    struct skipped_observations
    {
        std::uint64_t count;
        std::chrono::steady_clock::time_point noticed_at;
    };

    void count_skipped(std::uint64_t number, std::chrono::steady_clock::time_point now);
    void update_values(std::vector<observed_process> processes);
    void update_row(table_row& row);
    void sort_rows();

    const std::chrono::time_zone* zone;
    std::vector<table_row> shown;
    // Processes by PID that join the table when the rows next move.
    std::multimap<std::uint32_t, observed_process> waiting;
    std::chrono::steady_clock::time_point last_move;
    // Empty once the input no longer holds the rows.
    std::optional<std::chrono::steady_clock::time_point> last_input;
    table_sorting current_sorting{.column = table_column::cpu_usage, .is_descending = true};
    // By values of the current column.
    bool was_sorted = false;
    std::optional<snapshot_summary> last_snapshot;
    std::uint64_t last_number = 0;
    std::optional<skipped_observations> skipped;
};
