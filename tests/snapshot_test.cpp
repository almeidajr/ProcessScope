#include "collection.h"
#include "command.h"
#include "snapshot.h"
#include "table.h"
#include <gtest/gtest.h>

#include <TlHelp32.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <corecrt_io.h>
#include <corecrt_share.h>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <format>
#include <functional>
#include <iterator>
#include <locale>
#include <process.h>
#include <stdio.h> // NOLINT(hicpp-deprecated-headers,modernize-deprecated-headers): declares the CRT extension _fileno.
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <system_error>
#include <utility>
#include <vector>
#include <wil/resource.h>

TEST(process_table, retains_each_full_name_in_numeric_pid_order)
{
    const std::string name(250, 'a');
    std::vector<process_info> rows;
    constexpr auto two_digit_pid = 10U;
    rows.emplace_back(two_digit_pid, name + "1.exe");
    rows.emplace_back(2U, name + "2.exe");
    rows.emplace_back(0U, "Idle");
    rows.emplace_back(UINT32_MAX, "last");
    const auto expected = "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n         0                "
                          "N/A                  N/A  Idle\n         2                N/A                  N/A  " +
                          name + "2.exe\n        10                N/A                  N/A  " + name +
                          "1.exe\n4294967295                N/A                  N/A  last\n";
    EXPECT_EQ(process_table(std::move(rows)), expected);
}

TEST(process_table, rounds_exact_bytes_in_both_columns_regardless_of_locale)
{
    const auto previous = std::locale::global(std::locale("de-DE"));
    const auto restore = wil::scope_exit([&] { std::locale::global(previous); });
    const std::vector<measured_process> rows{
        {{10, "swap"}, {131072, 5243}},           {{0, "Idle"}, {0, UINT64_MAX}}, {{2, "tiny"}, {1, 5242}},
        {{UINT32_MAX, "large"}, {UINT64_MAX, 0}}, {{3, "small"}, {5242, 1}},      {{4, "half"}, {5243, 131072}},
        {{5, "carry"}, {1048575, 1048575}},       {{6, "empty"}, {0, 0}}};
    EXPECT_EQ(process_table(rows), "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n"
                                   "         0               0.00    17592186044416.00  Idle\n"
                                   "         2              <0.01                <0.01  tiny\n"
                                   "         3              <0.01                <0.01  small\n"
                                   "         4               0.01                 0.13  half\n"
                                   "         5               1.00                 1.00  carry\n"
                                   "         6               0.00                 0.00  empty\n"
                                   "        10               0.13                 0.01  swap\n"
                                   "4294967295  17592186044416.00                 0.00  large\n");
}

static auto missing_query() -> native_query
{
    SetLastError(ERROR_PROC_NOT_FOUND);
    return nullptr;
}

static constexpr auto cause = "GetProcAddress(NtQuerySystemInformation) failed (Windows error 127)";
static const auto warning =
    std::format("warning: {}. Tool Help supplied the process list without memory measurements.\n", cause);

static auto capture_command(tool_help api, command_output destination)
{
    struct command_result
    {
        int status;
        std::string error;
        std::string output;
    };

    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    const auto status = run_command({.resolve = missing_query, .fallback = api}, destination);
    return command_result{.status = status,
                          .error = testing::internal::GetCapturedStderr(),
                          .output = testing::internal::GetCapturedStdout()};
}

static auto event_name() -> std::wstring
{
    return std::format(L"ProcessScope-test-{}", _getpid());
}

static void expect_closed_snapshot()
{
    const wil::unique_handle remaining{OpenEventW(SYNCHRONIZE, FALSE, event_name().c_str())};
    EXPECT_FALSE(remaining);
}

static void expect_failure(tool_help api, const std::string& diagnostic)
{
    const auto [status, error, output] = capture_command(api, {});
    EXPECT_NE(status, 0);
    EXPECT_TRUE(output.empty());
    EXPECT_EQ(error, std::string(cause) + "\n" + diagnostic);
    expect_closed_snapshot();
}

static auto fail_capture(DWORD /*flags*/, DWORD /*pid*/) -> HANDLE
{
    SetLastError(ERROR_ACCESS_DENIED);
    return INVALID_HANDLE_VALUE;
}

TEST(command, reports_failed_capture)
{
    expect_failure({.capture = &fail_capture}, "CreateToolhelp32Snapshot failed (Windows error 5)\n");
}

static auto test_handle(DWORD /*flags*/, DWORD /*pid*/) -> HANDLE
{
    return CreateEventW(nullptr, FALSE, FALSE, event_name().c_str());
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

static auto next_row(HANDLE handle, PROCESSENTRY32W* entry) -> BOOL
{
    if (entry->th32ProcessID == 2)
    {
        entry->th32ProcessID = 1;
        std::ranges::copy(L"other.exe", std::begin(entry->szExeFile));
        return TRUE;
    }
    return fail_entry<ERROR_NO_MORE_FILES>(handle, entry);
}

TEST(collection, names_an_unnamed_idle_process)
{
    const auto result = collect_processes({.resolve = missing_query,
                                           .fallback = {.capture = test_handle,
                                                        .first = [](HANDLE, PROCESSENTRY32W*) -> BOOL { return TRUE; },
                                                        .next = fail_entry<ERROR_NO_MORE_FILES>}});
    ASSERT_TRUE(result);
    const auto& rows = std::get<std::vector<process_info>>(result->snapshot);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows.front().executable, "[System Process]");
}

TEST(collection, owns_names_after_entry_reuse_and_closes_the_snapshot)
{
    const auto result = collect_processes(
        {.resolve = missing_query, .fallback = {.capture = test_handle, .first = first_row, .next = &next_row}});
    ASSERT_TRUE(result);
    expect_closed_snapshot();
    const auto& rows = std::get<std::vector<process_info>>(result->snapshot);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_TRUE(std::ranges::any_of(
        rows, [](const auto& row) -> bool { return row.pid == 2 && row.executable == "brief.exe"; }, std::identity{}));
    EXPECT_TRUE(std::ranges::any_of(
        rows, [](const auto& row) -> bool { return row.pid == 1 && row.executable == "other.exe"; }, std::identity{}));
}

TEST(command, prints_owned_rows_at_normal_enumeration_end)
{
    const auto [status, error, output] =
        capture_command({.capture = test_handle, .first = first_row, .next = &next_row}, {});
    EXPECT_EQ(status, 0);
    EXPECT_EQ(error, warning);
    EXPECT_EQ(output, "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n         1                N/A   "
                      "               N/A  other.exe\n         2                N/A                  N/A  brief.exe\n");
}

TEST(process_table, preserves_unicode_and_escapes_row_and_terminal_controls)
{
    const std::string name = "é漢🌍\t\r\n\x{1b}\x{1f}\x{7f}\u{80}\u{85}\u{9f}\u{2028}\u{2029}.exe";
    std::vector<process_info> rows;
    rows.emplace_back(2U, name);
    EXPECT_EQ(process_table(std::move(rows)),
              "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n         2                N/A           "
              "       N/A  "
              "é漢🌍\\u0009\\u000d\\u000a\\u001b\\u001f\\u007f\\u0080\\u0085\\u009f\\u2028\\u2029.exe\n");
}

using unique_descriptor =
    wil::unique_any<int, decltype(&_close), &_close, wil::details::pointer_access_all, int, int, -1, int>;

static auto unicode_row(HANDLE /*snapshot*/, PROCESSENTRY32W* entry) -> BOOL
{
    entry->th32ProcessID = 2;
    std::ranges::copy(L"é漢🌍\x{D800}\t\x{DC00}\u{85}\u{2028}.exe", std::begin(entry->szExeFile));
    return TRUE;
}

static void restore_stdout(int saved, int out)
{
    EXPECT_EQ(_dup2(saved, out), 0);
}

static void print_unicode(int destination)
{
    const int out = _fileno(stdout);
    ASSERT_EQ(std::fflush(stdout), 0);
    const unique_descriptor saved{_dup(out)};
    ASSERT_TRUE(saved);
    ASSERT_EQ(_dup2(destination, out), 0);
    const auto restore = wil::scope_exit(std::bind_front(&restore_stdout, saved.get(), out));
    EXPECT_EQ(
        run_command(
            {.resolve = missing_query,
             .fallback = {.capture = test_handle, .first = &unicode_row, .next = fail_entry<ERROR_NO_MORE_FILES>}},
            {}),
        0);
}

static constexpr unsigned buffer_size = 4096;

static void check_unicode(int source)
{
    std::array<char, buffer_size> bytes{};
    const int count = _read(source, bytes.data(), buffer_size);
    ASSERT_GT(count, 0);
    const std::string_view output{bytes.data(), static_cast<std::size_t>(count)};
    const std::string_view newline = output.ends_with("\r\n") ? "\r\n" : "\n";
    EXPECT_EQ(output, std::format("       PID  Working Set (MiB)  Private Bytes (MiB)  Executable{0}         2         "
                                  "       N/A                  N/A  é漢🌍\u{fffd}\\u0009\u{fffd}\\u0085\\u2028.exe{0}",
                                  newline));
    EXPECT_EQ(_read(source, bytes.data(), buffer_size), 0);
}

TEST(command, redirects_unicode_to_file)
{
    unique_descriptor file;
    const auto name = std::format("snapshot-{}.tmp", _getpid());
    ASSERT_EQ(_sopen_s(file.put(), name.c_str(), _O_CREAT | _O_EXCL | _O_RDWR | _O_TEMPORARY | _O_TEXT, _SH_DENYRW,
                       _S_IREAD | _S_IWRITE),
              0);
    ASSERT_NO_FATAL_FAILURE(print_unicode(file.get()));
    ASSERT_NE(_setmode(file.get(), _O_BINARY), -1);
    ASSERT_EQ(_lseek(file.get(), 0, SEEK_SET), 0);
    check_unicode(file.get());
}

TEST(command, redirects_unicode_to_pipe)
{
    std::array<int, 2> ends{};
    ASSERT_EQ(_pipe(ends.data(), buffer_size, _O_BINARY), 0);
    const unique_descriptor reader{ends.front()};
    unique_descriptor writer{ends.back()};
    ASSERT_NO_FATAL_FAILURE(print_unicode(writer.get()));
    writer.reset(-1);
    check_unicode(reader.get());
}

[[noreturn]] static void broken_pipe(std::string_view /*table*/)
{
    throw std::system_error(std::make_error_code(std::errc::broken_pipe), "pipe closed");
}

static auto unexpected_flush(std::FILE* /*stream*/) -> int
{
    ADD_FAILURE() << "flush after print failure";
    return 0;
}

TEST(command, reports_print_failure_without_flushing)
{
    const auto [status, error, output] =
        capture_command({.capture = test_handle, .first = first_row, .next = fail_entry<ERROR_NO_MORE_FILES>},
                        {.print = &broken_pipe, .flush = &unexpected_flush});
    EXPECT_TRUE(output.empty());
    EXPECT_NE(status, 0);
    EXPECT_TRUE(error.starts_with(warning + "print failed: pipe closed"));
}

static auto full_disk(std::FILE* stream) -> int
{
    EXPECT_EQ(stream, stdout);
    errno = ENOSPC;
    return EOF;
}

TEST(command, reports_failed_final_stdout_flush)
{
    const auto [status, error, output] = capture_command(
        {.capture = test_handle, .first = first_row, .next = fail_entry<ERROR_NO_MORE_FILES>}, {.flush = &full_disk});
    EXPECT_NE(status, 0);
    EXPECT_EQ(error, warning + "flush failed (errno " + std::to_string(ENOSPC) + ")\n");
    EXPECT_EQ(output, "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n         2                N/A   "
                      "               N/A  brief.exe\n");
}
