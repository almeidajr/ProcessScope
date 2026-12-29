#include "arguments.h"
#include <optional>
#include <span>
#include <string_view>

auto parse_arguments(std::span<const char* const> arguments) -> std::optional<command_mode>
{
    if (arguments.empty())
    {
        return command_mode::snapshot;
    }
    if (arguments.size() == 1 && std::string_view{arguments.front()} == "--monitor")
    {
        return command_mode::monitor;
    }
    return std::nullopt;
}
