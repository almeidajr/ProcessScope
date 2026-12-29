#include "command.h"
#include "capture_failure.h"
#include "collection.h"
#include "table.h"
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <print>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

static auto diagnostic(windows_operation reason) -> std::string_view
{
    using enum windows_operation;
    switch (reason)
    {
    case lookup_module:
        return "GetModuleHandleW(ntdll.dll)";
    case resolve_export:
        return "GetProcAddress(NtQuerySystemInformation)";
    case convert_name:
        return "WideCharToMultiByte";
    case create_snapshot:
        return "CreateToolhelp32Snapshot";
    case first_entry:
        return "Process32FirstW";
    case next_entry:
        return "Process32NextW";
    }
    std::unreachable();
}

static auto diagnostic(native_operation reason) -> std::string_view
{
    using enum native_operation;
    switch (reason)
    {
    case query:
        return "NtQuerySystemInformation";
    case capacity_limit:
        return "NtQuerySystemInformation exceeded 64 MiB";
    case retry_exhaustion:
        return "NtQuerySystemInformation exhausted eight attempts";
    }
    std::unreachable();
}

static auto diagnostic(validation_error reason) -> std::string_view
{
    using enum validation_error;
    switch (reason)
    {
    case invalid_result_length:
        return "invalid native result length";
    case truncated_record:
        return "truncated native process record";
    case invalid_offset:
        return "invalid native record offset";
    case invalid_thread_count:
        return "invalid native thread count";
    case pid_out_of_range:
        return "native PID out of range";
    case invalid_name_range:
        return "invalid native executable name range";
    }
    std::unreachable();
}

static auto describe(windows_failure failure) -> std::string
{
    return std::format("{} failed (Windows error {})", diagnostic(failure.operation), failure.error);
}

static auto describe(native_failure failure) -> std::string
{
    return std::format("{} (NTSTATUS {:#010x})", diagnostic(failure.operation),
                       static_cast<std::uint32_t>(failure.status));
}

static auto describe(validation_error failure) -> std::string
{
    return std::format("{}", diagnostic(failure));
}

static auto describe_capture_failure(capture_failure failure) -> std::string
{
    return std::visit([](auto reason) -> std::string { return describe(reason); }, failure);
}

static auto render_and_warn_on_fallback(collected_snapshot snapshot) -> std::string
{
    if (auto* measured = std::get_if<measured_snapshot>(&snapshot))
    {
        return process_table(std::move(measured->rows));
    }
    auto& fallback = std::get<fallback_snapshot>(snapshot);
    std::println(stderr, "warning: {}. Tool Help supplied the process list without memory measurements.",
                 describe_capture_failure(fallback.native()));
    return process_table(std::move(fallback).rows());
}

auto run_command(collection_result result, command_output output) -> int
{
    if (!result)
    {
        std::println(stderr, "{}\n{}", describe_capture_failure(result.error().native),
                     describe_capture_failure(result.error().fallback));
        return EXIT_FAILURE;
    }
    const auto table = render_and_warn_on_fallback(std::move(*result));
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
