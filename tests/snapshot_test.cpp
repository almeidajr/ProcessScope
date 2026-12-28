#include "command.h"
#include "table.h"
#include <gtest/gtest.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <tlhelp32.h>
#include <utility>
#include <vector>

TEST(process_table, retains_each_full_name_in_numeric_pid_order)
{
    const std::string name(250, 'a');
    std::vector<process_row> rows;
    constexpr auto two_digit_pid = 10U;
    rows.emplace_back(two_digit_pid, name + "1.exe");
    rows.emplace_back(2U, name + "2.exe");
    rows.emplace_back(0U, "Idle");
    rows.emplace_back(UINT32_MAX, "last");
    const auto expected = "       PID Executable\n         0 Idle\n         2 " + name + "2.exe\n        10 " + name +
                          "1.exe\n4294967295 last\n";
    EXPECT_EQ(process_table(std::move(rows)), expected);
}

static void expect_failure(tool_help api, const std::string& diagnostic)
{
    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    const auto status = run_command(api);
    const auto error = testing::internal::GetCapturedStderr();
    const auto output = testing::internal::GetCapturedStdout();
    EXPECT_NE(status, 0);
    EXPECT_TRUE(output.empty());
    EXPECT_EQ(error, diagnostic);
}

TEST(command, reports_failed_capture)
{
    expect_failure({.capture = [](DWORD, DWORD) -> HANDLE {
                       SetLastError(ERROR_ACCESS_DENIED);
                       return INVALID_HANDLE_VALUE;
                   }},
                   "CreateToolhelp32Snapshot failed (Windows error 5)\n");
}

static auto test_handle(DWORD /*flags*/, DWORD /*pid*/) -> HANDLE
{
    return CreateEventW(nullptr, FALSE, FALSE, nullptr);
}

template <DWORD code> static auto fail_entry(HANDLE /*snapshot*/, PROCESSENTRY32W* /*entry*/) -> BOOL
{
    SetLastError(code);
    return FALSE;
}

TEST(command, reports_failed_first_entry)
{
    expect_failure({.capture = test_handle, .first = fail_entry<ERROR_NO_MORE_FILES>},
                   "Process32FirstW failed (Windows error 18)\n");
    expect_failure({.capture = test_handle, .first = fail_entry<ERROR_INVALID_HANDLE>},
                   "Process32FirstW failed (Windows error 6)\n");
}

static auto first_row(HANDLE /*snapshot*/, PROCESSENTRY32W* entry) -> BOOL
{
    entry->th32ProcessID = 2;
    std::ranges::copy(L"brief.exe", std::begin(entry->szExeFile));
    return TRUE;
}

TEST(command, discards_rows_on_unexpected_next_entry_failure)
{
    expect_failure({.capture = test_handle, .first = first_row, .next = fail_entry<ERROR_INVALID_HANDLE>},
                   "Process32NextW failed (Windows error 6)\n");
}

TEST(command, prints_owned_rows_at_normal_enumeration_end)
{
    const auto next = [](HANDLE handle, PROCESSENTRY32W* entry) -> BOOL {
        if (entry->th32ProcessID == 2)
        {
            entry->th32ProcessID = 1;
            std::ranges::copy(L"other.exe", std::begin(entry->szExeFile));
            return TRUE;
        }
        return fail_entry<ERROR_NO_MORE_FILES>(handle, entry);
    };
    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    const auto status = run_command({.capture = test_handle, .first = first_row, .next = next});
    const auto error = testing::internal::GetCapturedStderr();
    const auto output = testing::internal::GetCapturedStdout();
    EXPECT_EQ(status, 0);
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(output, "       PID Executable\n         1 other.exe\n         2 brief.exe\n");
}

TEST(process_table, preserves_unicode_and_escapes_row_and_terminal_controls)
{
    const std::string name = "é漢🌍\t\r\n\x1b\x1f\x7f\u0080\u0085\u009f\u2028\u2029.exe";
    std::vector<process_row> rows;
    rows.emplace_back(2U, name);
    EXPECT_EQ(process_table(std::move(rows)),
              "       PID Executable\n         2 "
              "é漢🌍\\u0009\\u000d\\u000a\\u001b\\u001f\\u007f\\u0080\\u0085\\u009f\\u2028\\u2029.exe\n");
}

TEST(command, prints_unicode_and_replaces_unpaired_surrogates)
{
    const auto first = [](HANDLE /*snapshot*/, PROCESSENTRY32W* entry) -> BOOL {
        entry->th32ProcessID = 2;
        std::ranges::copy(L"é漢🌍\xD800\t\xDC00\u0085\u2028.exe", std::begin(entry->szExeFile));
        return TRUE;
    };
    testing::internal::CaptureStdout();
    const auto status = run_command({.capture = test_handle, .first = first, .next = fail_entry<ERROR_NO_MORE_FILES>});
    const auto output = testing::internal::GetCapturedStdout();
    EXPECT_EQ(status, 0);
    EXPECT_EQ(output, "       PID Executable\n         2 é漢🌍\ufffd\\u0009\ufffd\\u0085\\u2028.exe\n");
}

TEST(command, reports_print_failure_without_flushing)
{
    const auto print = [](std::string_view) -> void {
        throw std::system_error(std::make_error_code(std::errc::broken_pipe), "pipe closed");
    };
    const auto flush = [](std::FILE*) -> int {
        ADD_FAILURE() << "flush after print failure";
        return 0;
    };
    testing::internal::CaptureStderr();
    const auto status =
        run_command({.capture = test_handle, .first = first_row, .next = fail_entry<ERROR_NO_MORE_FILES>},
                    {.print = print, .flush = flush});
    const auto error = testing::internal::GetCapturedStderr();
    EXPECT_NE(status, 0);
    EXPECT_TRUE(error.starts_with("print failed: pipe closed"));
}

TEST(command, reports_failed_final_stdout_flush)
{
    const auto flush = [](std::FILE* stream) -> int {
        EXPECT_EQ(stream, stdout);
        errno = ENOSPC;
        return EOF;
    };
    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    const auto status = run_command(
        {.capture = test_handle, .first = first_row, .next = fail_entry<ERROR_NO_MORE_FILES>}, {.flush = flush});
    const auto error = testing::internal::GetCapturedStderr();
    const auto output = testing::internal::GetCapturedStdout();
    EXPECT_NE(status, 0);
    EXPECT_EQ(error, "flush failed (errno " + std::to_string(ENOSPC) + ")\n");
    EXPECT_EQ(output, "       PID Executable\n         2 brief.exe\n");
}
