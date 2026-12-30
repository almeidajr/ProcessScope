#include "capture_failure.h"
#include "diagnostics.h"
#include <gtest/gtest.h>

#include <cstdint>

TEST(describe_capture_failure, names_the_windows_function_and_error)
{
    using enum windows_operation;
    const auto text = [](windows_operation operation, std::uint32_t error) {
        return describe_capture_failure(windows_failure{.operation = operation, .error = error});
    };
    EXPECT_EQ(text(lookup_module, 126), "GetModuleHandleW(ntdll.dll) failed (Windows error 126)");
    EXPECT_EQ(text(resolve_export, 127), "GetProcAddress(NtQuerySystemInformation) failed (Windows error 127)");
    EXPECT_EQ(text(convert_name, 1113), "WideCharToMultiByte failed (Windows error 1113)");
    EXPECT_EQ(text(create_snapshot, 5), "CreateToolhelp32Snapshot failed (Windows error 5)");
    EXPECT_EQ(text(first_entry, 18), "Process32FirstW failed (Windows error 18)");
    EXPECT_EQ(text(next_entry, 6), "Process32NextW failed (Windows error 6)");
}

TEST(describe_capture_failure, names_the_native_query_limit_and_status)
{
    using enum native_operation;
    const auto text = [](native_operation operation, std::uint32_t status) {
        return describe_capture_failure(
            native_failure{.operation = operation, .status = static_cast<std::int32_t>(status)});
    };
    EXPECT_EQ(text(query, 0xc0000022), "NtQuerySystemInformation (NTSTATUS 0xc0000022)");
    EXPECT_EQ(text(query, 0x1), "NtQuerySystemInformation (NTSTATUS 0x00000001)");
    EXPECT_EQ(text(capacity_limit, 0xc0000004), "NtQuerySystemInformation exceeded 64 MiB (NTSTATUS 0xc0000004)");
    EXPECT_EQ(text(retry_exhaustion, 0xc0000004),
              "NtQuerySystemInformation exhausted eight attempts (NTSTATUS 0xc0000004)");
}

TEST(describe_capture_failure, explains_each_invalid_native_record)
{
    using enum validation_error;
    EXPECT_EQ(describe_capture_failure(invalid_result_length), "invalid native result length");
    EXPECT_EQ(describe_capture_failure(truncated_record), "truncated native process record");
    EXPECT_EQ(describe_capture_failure(invalid_offset), "invalid native record offset");
    EXPECT_EQ(describe_capture_failure(invalid_thread_count), "invalid native thread count");
    EXPECT_EQ(describe_capture_failure(pid_out_of_range), "native PID out of range");
    EXPECT_EQ(describe_capture_failure(invalid_name_range), "invalid native executable name range");
}
