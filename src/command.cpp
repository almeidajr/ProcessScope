#include "command.h"
#include "arguments.h"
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
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

static auto render_and_warn_on_fallback(collected_snapshot snapshot) -> std::string
{
    if (auto* measured = std::get_if<measured_snapshot>(&snapshot))
    {
        return process_table(std::move(measured->rows));
    }
    auto& fallback = std::get<fallback_snapshot>(snapshot);
    std::println(stderr, "{}", fallback_warning(fallback.native()));
    return process_table(std::move(fallback).rows());
}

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
    return write_output(render_and_warn_on_fallback(std::move(*result)), output) ? EXIT_SUCCESS : EXIT_FAILURE;
}

static auto header_line(const monitoring_observation& observation, std::string_view outcome) -> std::string
{
    using std::chrono::milliseconds;
    const std::chrono::zoned_time local{std::chrono::current_zone(),
                                        std::chrono::floor<milliseconds>(observation.completed_at)};
    const auto elapsed = observation.since_previous
                             .transform([](auto time) -> std::string {
                                 return std::format("{} ms", std::chrono::round<milliseconds>(time).count());
                             })
                             .value_or("N/A");
    return std::format("Observation {} | {:%T} | {} | {}\n", observation.number, local, elapsed, outcome);
}

static void print_notice(const monitoring_observation& observation)
{
    switch (observation.notice)
    {
    case monitoring_notice::none:
        return;
    case monitoring_notice::warning:
        std::println(stderr, "{}",
                     observation.result ? fallback_warning(std::get<fallback_snapshot>(*observation.result).native())
                                        : collection_warning(observation.result.error()));
        return;
    case monitoring_notice::recovery:
        std::println(stderr, "Native collection recovered.");
        return;
    }
}

static auto render(monitoring_observation observation) -> std::string
{
    if (!observation.result)
    {
        return header_line(observation, "Failed");
    }
    if (auto* measured = std::get_if<measured_snapshot>(&*observation.result))
    {
        return header_line(observation, "Successful") +
               monitoring_table(std::move(measured->rows), observation.changes);
    }
    auto& fallback = std::get<fallback_snapshot>(*observation.result);
    return header_line(observation, "Degraded") + monitoring_table(std::move(fallback).rows(), observation.changes);
}

static auto run_monitor(std::chrono::milliseconds interval, std::stop_source& cancellation, command_output output,
                        const monitoring_api& api) -> int
try
{
    const auto ctrl_c = cancel_on_ctrl_c(cancellation);
    int status = EXIT_SUCCESS;
    const auto print = [&status, &cancellation, output](monitoring_observation observation) {
        print_notice(observation);
        if (!write_output(render(std::move(observation)), output))
        {
            status = EXIT_FAILURE;
            cancellation.request_stop();
        }
    };
    run_monitoring(interval, cancellation.get_token(), print, api);
    return status;
}
catch (const std::runtime_error& failure)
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
    switch (options->mode)
    {
    case command_mode::snapshot:
        return run_command(api.capture(), output);
    case command_mode::monitor:
        return run_monitor(options->interval, cancellation, output, api);
    case command_mode::help:
        return write_output(usage_text, output) ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    std::unreachable();
}
