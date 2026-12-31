#pragma once
#include "monitoring.h"
#include "snapshot.h"
#include <array>
#include <chrono>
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

inline constexpr std::string_view copy_command_text = "Copy\tCtrl+C";
inline constexpr std::string_view sort_command_text = "Sort by";
inline constexpr std::string_view update_order_command_text = "Update row order\tF5";
inline constexpr std::string_view filter_box_text = "Filter by name or PID";
inline constexpr std::string_view filter_box_hint = "Filter by name or PID (Ctrl+F)";

struct table_sorting
{
    table_column column;
    bool is_descending;
};

struct interval_choice
{
    std::chrono::milliseconds length;
    std::string_view text;
};

// Each text starts with its own character, which chooses it in the menu.
inline constexpr std::array interval_choices{
    interval_choice{.length = std::chrono::milliseconds{500}, .text = "0.5 seconds"},
    interval_choice{.length = std::chrono::seconds{1}, .text = "1 second"},
    interval_choice{.length = std::chrono::seconds{2}, .text = "2 seconds"},
    interval_choice{.length = std::chrono::seconds{5}, .text = "5 seconds"},
};

enum class session_change : std::uint8_t
{
    none,
    start,
    end
};

enum class monitoring_state : std::uint8_t
{
    running,
    paused,
    // By an error, until the user resumes.
    stopped
};

// What changed since the table last showed a process.
enum class process_mark : std::uint8_t
{
    none,
    arrived,
    unknown_continuity,
    ended
};

enum class message_kind : std::uint8_t
{
    degraded,
    failed,
    recovered,
    stopped
};

struct monitoring_message
{
    message_kind kind;
    std::string text;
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

struct observation_context
{
    // Whether any observation since the last one shown was degraded or failed, including this one.
    bool has_problem;
    // The flag alone does not reveal Narrator.
    bool is_screen_reader_flag_set;
};

// Decides everything the window shows. All text is UTF-8.
class monitoring_view
{
  public:
    explicit monitoring_view(const std::chrono::time_zone& local_zone);

    // While a screen reader runs, rows move only when the user asks for it. Returns whether there is a new message to
    // announce.
    auto observe(monitoring_observation observation, observation_context context,
                 std::chrono::steady_clock::time_point now) -> bool;

    // For an error that ended the session. There is always a new message to announce.
    void stop(std::string_view cause);
    auto pause_or_resume(std::chrono::steady_clock::time_point now) -> session_change;
    // Takes an index of interval_choices.
    auto choose_interval(std::size_t choice) -> session_change;

    // Choosing the current column again reverses the direction.
    void sort_by(table_column column, std::chrono::steady_clock::time_point now);
    // Also adds the waiting processes. Works even while the rows are held.
    void move_rows(std::chrono::steady_clock::time_point now);
    // Shows only the processes whose name contains the text or whose PID starts with it. Another filter also moves the
    // rows.
    void filter_by(std::string_view text, std::chrono::steady_clock::time_point now);
    // For mouse or keyboard input in the table.
    void hold_rows(std::chrono::steady_clock::time_point now);
    // An open menu also holds the rows.
    void set_menu_open(bool is_open, std::chrono::steady_clock::time_point now);
    // The selection and focus stay with their processes when rows move.
    void set_position(table_position position);

    [[nodiscard]] auto sorting() const -> const table_sorting&;
    // For screen readers.
    [[nodiscard]] auto table_name() const -> std::string;
    // Only those that match the filter.
    [[nodiscard]] auto rows() const
    {
        return matching |
               std::views::transform([this](std::size_t index) -> const table_row& { return shown.at(index); });
    }
    [[nodiscard]] auto row_at(std::size_t index) const -> const table_row&;
    [[nodiscard]] auto position() const -> table_position;
    // The first row, from the given one and around the end, whose original name starts with the text.
    [[nodiscard]] auto find_name(std::string_view text, std::size_t first) const -> std::optional<std::size_t>;
    // The selected row as shown, with a tab between the cells. Empty without a selected row.
    [[nodiscard]] auto copied_text() const -> std::optional<std::string>;
    [[nodiscard]] auto message() const -> const std::optional<monitoring_message>&;
    [[nodiscard]] auto status_text() const -> std::string;
    [[nodiscard]] auto title() const -> std::string;
    [[nodiscard]] auto pause_command_text() const -> std::string;
    [[nodiscard]] auto interval_command_text() const -> std::string;
    // An index of interval_choices.
    [[nodiscard]] auto chosen_interval() const -> std::size_t;

  private:
    struct snapshot_summary
    {
        std::size_t process_count;
        std::chrono::system_clock::time_point completed_at;
        bool is_awaiting_cpu_usage;
        bool is_degraded;
        // The first snapshot has nothing to compare with.
        bool is_first;
    };

    struct skipped_observations
    {
        std::uint64_t count;
        std::chrono::steady_clock::time_point noticed_at;
    };

    auto update_message(const std::optional<monitoring_problem>& problem, bool has_problem,
                        std::chrono::steady_clock::time_point now) -> bool;
    [[nodiscard]] auto describe(const monitoring_problem& problem) const -> monitoring_message;
    // Empty before the first snapshot.
    [[nodiscard]] auto table_time_text() const -> std::string;
    void forget_session();
    void release_rows(std::chrono::steady_clock::time_point now);
    void count_skipped(std::uint64_t number, std::chrono::steady_clock::time_point now);
    // Only two normal snapshots can tell for each process whether its continuity is unknown.
    void update_values(std::vector<observed_process> processes, bool can_mark_unknown);
    // Marks have no timer: their time is over at the first snapshot after it.
    [[nodiscard]] auto is_mark_over(const table_row& row) const -> bool;
    void update_row(table_row& row, bool can_mark_unknown);
    void add_waiting(process_mark mark, std::chrono::steady_clock::time_point now);
    void sort_rows();
    [[nodiscard]] auto is_match(const observed_process& process) const -> bool;
    // Belongs after every change to the rows or their order.
    void find_matches();
    [[nodiscard]] auto matching_waiting_count() const -> std::ptrdiff_t;
    // Takes the number of all processes in the last snapshot.
    [[nodiscard]] auto process_count_text(std::size_t all) const -> std::string;

    const std::chrono::time_zone* zone;
    monitoring_state state = monitoring_state::running;
    std::size_t interval_index = 1;
    // Without spaces at its ends.
    std::string filter;
    // Also has the rows that do not match, so that they are up to date when the filter changes.
    std::vector<table_row> shown;
    // Indexes of the shown rows.
    std::vector<std::size_t> matching;
    // Processes by PID that join the table when the rows next move.
    std::multimap<std::uint32_t, observed_process> waiting;
    std::chrono::steady_clock::time_point last_move;
    // Empty once the input no longer holds the rows.
    std::optional<std::chrono::steady_clock::time_point> last_input;
    bool is_menu_open = false;
    table_sorting current_sorting{.column = table_column::cpu_usage, .is_descending = true};
    // By values of the current column.
    bool was_sorted = false;
    std::optional<snapshot_summary> last_snapshot;
    std::chrono::steady_clock::time_point last_shown;
    std::uint64_t last_number = 0;
    std::optional<skipped_observations> skipped;
    // The one that the message describes.
    std::optional<monitoring_problem> shown_problem;
    std::optional<monitoring_message> current_message;
    std::chrono::steady_clock::time_point recovered_at;
};
