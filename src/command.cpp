#include "command.h"
#include "collection.h"
#include "table.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <print>
#include <string>
#include <system_error>
#include <utility>
#include <variant>

static auto describe(capture_failure failure) -> std::string
{
    if (failure.status.has_value())
    {
        return std::format("{} (NTSTATUS {:#010x})", failure.operation, static_cast<DWORD>(*failure.status));
    }
    if (!failure.error.has_value())
    {
        return std::format("{}", failure.operation);
    }
    return std::format("{} failed (Windows error {})", failure.operation, *failure.error);
}

static auto render(collected_snapshot snapshot) -> std::string
{
    if (auto* measured = std::get_if<measured_snapshot>(&snapshot))
    {
        return process_table(std::move(measured->rows));
    }
    auto& fallback = std::get<fallback_snapshot>(snapshot);
    std::println(stderr, "warning: {}. Tool Help supplied the process list without memory measurements.",
                 describe(fallback.native()));
    return process_table(std::move(fallback).rows());
}

auto run_command(const collection_api& api, command_output output) -> int
{
    auto result = collect_processes(api);
    if (!result)
    {
        std::println(stderr, "{}\n{}", describe(result.error().native), describe(result.error().fallback));
        return EXIT_FAILURE;
    }
    const auto table = render(std::move(*result));
    try
    {
        output.print(table);
    }
    catch (const std::system_error& failure)
    {
        std::println(stderr, "print failed: {}", failure.what());
        return EXIT_FAILURE;
    }
    if (output.flush(stdout) != 0)
    {
        const int flush_error = errno;
        std::println(stderr, "flush failed (errno {})", flush_error);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
