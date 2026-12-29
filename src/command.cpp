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
#include <cstdlib>
#include <format>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

static auto write_output(std::string_view text, const command_output& output) -> bool
{
    try
    {
        output.print(text);
    }
    catch (const std::system_error& failure)
    {
        output.diagnose(std::format("print failed: {}\n", failure.what()));
        return false;
    }
    if (output.flush() != 0)
    {
        const int flush_error = errno;
        output.diagnose(std::format("flush failed (errno {})\n", flush_error));
        return false;
    }
    return true;
}

static auto run_snapshot(collection_result result, const command_output& output) -> int
{
    if (!result)
    {
        output.diagnose(std::format("{}\n{}\n", describe_capture_failure(result.error().native),
                                    describe_capture_failure(result.error().fallback)));
        return EXIT_FAILURE;
    }
    if (result->cause)
    {
        output.diagnose(fallback_warning(*result->cause) + "\n");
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

static auto notice_text(const monitoring_notice& notice) -> std::optional<std::string>
{
    if (const auto* problem = std::get_if<monitoring_problem>(&notice))
    {
        return std::visit([](const auto& failure) { return describe(failure); }, *problem) + "\n";
    }
    if (std::holds_alternative<monitoring_recovery>(notice))
    {
        return "Native collection recovered.\n";
    }
    return std::nullopt;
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

static auto run_monitor(std::chrono::milliseconds interval, std::stop_source& cancellation,
                        const command_output& output, const monitoring_api& api) -> int
try
{
    const auto ctrl_c = cancel_on_ctrl_c(cancellation);
    int status = EXIT_SUCCESS;
    const auto print = [&status, &cancellation, &output](const monitoring_observation& observation) {
        if (const auto notice = notice_text(observation.notice))
        {
            output.diagnose(*notice);
        }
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
    output.diagnose(std::format("monitoring stopped: {}\n", failure.what()));
    return EXIT_FAILURE;
}

auto run_command(std::span<const char* const> arguments, std::stop_source cancellation, const command_output& output,
                 const monitoring_api& api) -> int
{
    const auto options = parse_arguments(arguments);
    if (!options)
    {
        output.diagnose(std::format("{}\n{}", options.error(), usage_text));
        return EXIT_FAILURE;
    }
    using enum command_mode;
    switch (options->mode)
    {
    case snapshot:
        return run_snapshot(api.capture(), output);
    case monitor:
        return run_monitor(options->interval, cancellation, output, api);
    case help:
        return write_output(usage_text, output) ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    std::unreachable();
}
