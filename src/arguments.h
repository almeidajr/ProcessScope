#pragma once
#include <chrono>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

enum class command_mode : std::uint8_t
{
    snapshot,
    monitor,
    help
};

inline constexpr std::chrono::milliseconds default_monitoring_interval{1000};

struct command_options
{
    command_mode mode = command_mode::snapshot;
    std::chrono::milliseconds interval = default_monitoring_interval;
};

inline constexpr std::string_view usage_text =
    "Usage: ProcessScope.exe [--monitor [--interval <milliseconds>] | --help]\n"
    "\n"
    "Without options, ProcessScope prints one Process Snapshot.\n"
    "\n"
    "Options:\n"
    "  --monitor                  Print a Monitoring Observation at each interval until Ctrl+C.\n"
    "  --interval <milliseconds>  Set the monitoring interval, at least 100. The default is 1000.\n"
    "  --help                     Print this help.\n";

// Takes the arguments without the program name. Returns a description of the first problem if they are invalid.
auto parse_arguments(std::span<const char* const> arguments) -> std::expected<command_options, std::string>;
