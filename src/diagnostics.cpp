#include "diagnostics.h"
#include "capture_failure.h"
#include "collection.h"
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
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

auto describe_capture_failure(capture_failure failure) -> std::string
{
    return std::visit([](auto reason) -> std::string { return describe(reason); }, failure);
}

auto fallback_warning(capture_failure native) -> std::string
{
    return std::format("warning: {}. Tool Help supplied the process list without memory measurements.",
                       describe_capture_failure(native));
}

auto collection_warning(collection_failure failure) -> std::string
{
    return std::format("warning: {}. {}. No process list is available.", describe_capture_failure(failure.native),
                       describe_capture_failure(failure.fallback));
}
