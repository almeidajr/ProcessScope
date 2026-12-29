#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

enum class command_mode : std::uint8_t
{
    snapshot,
    monitor
};

inline constexpr std::string_view usage_text = "Usage: ProcessScope.exe [--monitor]";

// Takes the arguments without the program name. Returns nothing if they are not recognized.
auto parse_arguments(std::span<const char* const> arguments) -> std::optional<command_mode>;
