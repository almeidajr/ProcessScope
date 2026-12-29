#include "command.h"
#include "arguments.h"
#include "capture_failure.h"
#include "collection.h"
#include "ctrl_c.h"
#include "diagnostics.h"
#include "monitoring.h"
#include "table.h"
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <print>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

static auto write_output(std::string_view text, command_output output) -> bool
{
    try
    {
        output.print(text);
    }
    catch (const std::system_error& failure)
    {
        std::println(stderr, "print failed: {}", failure.what());
        return false;
    }
    if (output.flush(stdout) != 0)
    {
        const int flush_error = errno;
        std::println(stderr, "flush failed (errno {})", flush_error);
        return false;
    }
    return true;
}

auto run_command(collection_result result, command_output output) -> int
{
    if (!result)
    {
        std::println(stderr, "{}\n{}", describe_capture_failure(result.error().native),
                     describe_capture_failure(result.error().fallback));
        return EXIT_FAILURE;
    }
    if (result->cause)
    {
        std::println(stderr, "{}", fallback_warning(*result->cause));
    }
    return write_output(process_table(std::move(result->rows)), output) ? EXIT_SUCCESS : EXIT_FAILURE;
}

static auto header_line(const monitoring_observation& observation, std::string_view outcome) -> std::string
{
    using std::chrono::milliseconds;
    const std::chrono::zoned_time local{std::chrono::current_zone(),
                                        std::chrono::floor<milliseconds>(observation.completed_at)};
    const auto elapsed =
        observation.since_previous
            .transform([](auto time) { return std::format("{} ms", std::chrono::round<milliseconds>(time).count()); })
            .value_or("N/A");
    return std::format("Observation {} | {:%T} | {} | {}\n", observation.number, local, elapsed, outcome);
}

static auto describe(const capture_failure& native) -> std::string
{
    return fallback_warning(native);
}

static auto describe(const collection_failure& failure) -> std::string
{
    return collection_warning(failure);
}

static void print_notice(const monitoring_notice& notice)
{
    if (const auto* problem = std::get_if<monitoring_problem>(&notice))
    {
        std::println(stderr, "{}", std::visit([](const auto& failure) { return describe(failure); }, *problem));
    }
    else if (std::holds_alternative<monitoring_recovery>(notice))
    {
        std::println(stderr, "Native collection recovered.");
    }
}

static auto render(const monitoring_observation& observation) -> std::string
{
    if (!observation.outcome)
    {
        return header_line(observation, "Failed");
    }
    const auto& [processes, departures, cause] = *observation.outcome;
    return header_line(observation, cause ? "Degraded" : "Successful") + monitoring_table(processes, departures);
}

static auto run_monitor(std::chrono::milliseconds interval, std::stop_source& cancellation, command_output output,
                        const monitoring_api& api) -> int
try
{
    const auto ctrl_c = cancel_on_ctrl_c(cancellation);
    int status = EXIT_SUCCESS;
    const auto print = [&status, &cancellation, output](const monitoring_observation& observation) {
        print_notice(observation.notice);
        if (!write_output(render(observation), output))
        {
            status = EXIT_FAILURE;
            cancellation.request_stop();
        }
    };
    run_monitoring({.interval = interval, .cancellation = cancellation.get_token(), .consumer = print}, api);
    return status;
}
catch (const std::system_error& failure)
{
    std::println(stderr, "monitoring stopped: {}", failure.what());
    return EXIT_FAILURE;
}

auto run_command(std::span<const char* const> arguments, std::stop_source cancellation, command_output output,
                 const monitoring_api& api) -> int
{
    const auto options = parse_arguments(arguments);
    if (!options)
    {
        std::print(stderr, "{}\n{}", options.error(), usage_text);
        return EXIT_FAILURE;
    }
    using enum command_mode;
    switch (options->mode)
    {
    case snapshot:
        return run_command(api.capture(), output);
    case monitor:
        return run_monitor(options->interval, cancellation, output, api);
    case help:
        return write_output(usage_text, output) ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    std::unreachable();
}
