#pragma once

#include "collection.h"
#include "monitoring.h"
#include "monitoring_view.h"
#include "snapshot.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

inline constexpr std::uint64_t mib = 1048576;

inline constexpr auto move_interval = std::chrono::seconds{5};

inline constexpr auto hold_time = std::chrono::seconds{3};

inline constexpr auto mark_time = std::chrono::seconds{3};

auto make_view() -> monitoring_view;

// Without CPU Usage, as in the first observation.
auto process(std::uint32_t pid, std::string name) -> observed_process;

auto process(std::uint32_t pid, std::string name, double cpu_usage) -> observed_process;

// As in a degraded capture.
auto bare_process(std::uint32_t pid, std::string name) -> observed_process;

// The time also gives the number of the observation, because one completes every second.
auto observation_at(std::chrono::seconds time, std::expected<observed_snapshot, collection_failure> outcome)
    -> monitoring_observation;

// Returns whether there is a new message.
auto show_outcome(monitoring_view& view, std::chrono::seconds time,
                  std::expected<observed_snapshot, collection_failure> outcome) -> bool;

auto show(monitoring_view& view, std::chrono::seconds time, std::initializer_list<observed_process> processes) -> bool;

auto show_degraded(monitoring_view& view, std::chrono::seconds time, std::initializer_list<observed_process> processes)
    -> bool;

auto show_failed(monitoring_view& view, std::chrono::seconds time) -> bool;

auto column(const monitoring_view& view, table_column shown) -> std::vector<std::string>;

auto pids(const monitoring_view& view) -> std::vector<std::string>;

auto cpu_usages(const monitoring_view& view) -> std::vector<std::string>;

auto names(const monitoring_view& view) -> std::vector<std::string>;

auto texts(std::initializer_list<std::string> values) -> std::vector<std::string>;

void select(monitoring_view& view, std::size_t row);

using optional_row = std::optional<std::size_t>;

// The selected and the focused row.
auto position(const monitoring_view& view) -> std::pair<optional_row, optional_row>;

inline constexpr std::pair<optional_row, optional_row> nowhere;

void sort_by(monitoring_view& view, std::chrono::seconds time, table_column column);

void show_with_screen_reader_flag(monitoring_view& view, std::chrono::seconds time,
                                  std::initializer_list<observed_process> processes);

inline constexpr std::size_t five_seconds = 3;

// The first observations of a new session, after rows were already sorted by CPU Usage.
void expect_new_session(monitoring_view& view);
