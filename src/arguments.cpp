#include "arguments.h"
#include "monitoring.h"
#include <charconv>
#include <chrono>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

static auto parse_interval(std::string_view text) -> std::expected<std::chrono::milliseconds, std::string>
{
    if (text.empty() || text.find_first_not_of("0123456789", 0) != std::string_view::npos)
    {
        return std::unexpected(std::format("--interval {:?} is not a whole number of milliseconds.", text));
    }
    constexpr int decimal = 10;
    std::chrono::milliseconds::rep count{};
    // Only overflow can fail once every character is a digit.
    if (std::from_chars(std::to_address(text.begin()), std::to_address(text.end()), count, decimal).ec != std::errc{})
    {
        return std::unexpected(std::format("--interval {} is too large.", text));
    }
    const std::chrono::milliseconds interval{count};
    if (interval < minimum_monitoring_interval)
    {
        return std::unexpected(std::format("--interval {} is below the minimum of {} milliseconds.", text,
                                           minimum_monitoring_interval.count()));
    }
    return interval;
}

auto parse_arguments(std::span<const char* const> arguments) -> std::expected<command_options, std::string>
{
    const auto count = arguments.size();
    command_options options;
    std::optional<std::chrono::milliseconds> interval;
    while (!arguments.empty())
    {
        const std::string_view name{arguments.front()};
        arguments = arguments | std::views::drop(1);
        if ((name == "--monitor" && options.mode == command_mode::monitor) || (name == "--interval" && interval))
        {
            return std::unexpected(std::format("{} is given more than once.", name));
        }
        if (name == "--monitor")
        {
            options.mode = command_mode::monitor;
        }
        else if (name == "--interval")
        {
            if (arguments.empty())
            {
                return std::unexpected("--interval requires a value.");
            }
            const auto parsed = parse_interval(arguments.front());
            if (!parsed)
            {
                return std::unexpected(parsed.error());
            }
            interval = *parsed;
            arguments = arguments | std::views::drop(1);
        }
        else if (name == "--help")
        {
            if (count > 1)
            {
                return std::unexpected("--help must be the only argument.");
            }
            options.mode = command_mode::help;
        }
        else
        {
            return std::unexpected(std::format("Unknown argument {:?}.", name));
        }
    }
    if (interval && options.mode != command_mode::monitor)
    {
        return std::unexpected("--interval requires --monitor.");
    }
    options.interval = interval.value_or(options.interval);
    return options;
}
