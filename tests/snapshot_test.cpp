#include "capture_failure.h"
#include "collection.h"
#include "collection_detail.h"
#include "command.h"
#include "native_record.h"
#include "redirected_stdout.h"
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
#include <expected>
#include <fcntl.h>
#include <format>
#include <functional>
#include <iterator>
#include <locale>
#include <memory>
#include <process.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <system_error>
#include <utility>
#include <vector>
#include <wil/resource.h>
#include <winternl.h>

TEST(process_table, retains_each_full_name_in_numeric_pid_order)
{
    const std::string name(250, 'a');
    process_rows rows;
    constexpr auto two_digit_pid = 10U;
    rows.push_back({.info = {.pid = two_digit_pid, .executable = name + "1.exe"}});
    rows.push_back({.info = {.pid = 2, .executable = name + "2.exe"}});
    rows.push_back({.info = {.pid = 0, .executable = "Idle"}});
    rows.push_back({.info = {.pid = UINT32_MAX, .executable = "last"}});
    const auto expected = "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n         0                "
                          "N/A                  N/A  Idle\n         2                N/A                  N/A  " +
                          name + "2.exe\n        10                N/A                  N/A  " + name +
                          "1.exe\n4294967295                N/A                  N/A  last\n";
    EXPECT_EQ(process_table(std::move(rows)), expected);
}

static void restore_locale(const std::locale& previous)
{
    std::locale::global(previous);
}

TEST(process_table, rounds_exact_bytes_in_both_columns_regardless_of_locale)
{
    const auto previous = std::locale::global(std::locale("de-DE", std::locale::all));
    const auto restore = wil::scope_exit(std::bind_front(&restore_locale, previous));
    constexpr auto below_threshold = 5242U;
    constexpr auto above_threshold = 5243U;
    constexpr auto tie = 131072U;
    constexpr auto carry = 1048575U;
    constexpr auto two_digit_pid = 10U;
    constexpr auto carry_pid = 5U;
    constexpr auto zero_pid = 6U;
    process_rows rows;
    rows.push_back({.info = {.pid = two_digit_pid, .executable = "swap"},
                    .memory = process_memory{.working_set = tie, .private_bytes = above_threshold}});
    rows.push_back({.info = {.pid = 0, .executable = "Idle"},
                    .memory = process_memory{.working_set = 0, .private_bytes = UINT64_MAX}});
    rows.push_back({.info = {.pid = 2, .executable = "tiny"},
                    .memory = process_memory{.working_set = 1, .private_bytes = below_threshold}});
    rows.push_back({.info = {.pid = UINT32_MAX, .executable = "large"},
                    .memory = process_memory{.working_set = UINT64_MAX, .private_bytes = 0}});
    rows.push_back({.info = {.pid = 3, .executable = "small"},
                    .memory = process_memory{.working_set = below_threshold, .private_bytes = 1}});
    rows.push_back({.info = {.pid = 4, .executable = "half"},
                    .memory = process_memory{.working_set = above_threshold, .private_bytes = tie}});
    rows.push_back({.info = {.pid = carry_pid, .executable = "carry"},
                    .memory = process_memory{.working_set = carry, .private_bytes = carry}});
    rows.push_back({.info = {.pid = zero_pid, .executable = "empty"},
                    .memory = process_memory{.working_set = 0, .private_bytes = 0}});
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

static auto missing_module(LPCWSTR /*name*/) -> HMODULE
{
    SetLastError(ERROR_MOD_NOT_FOUND);
    return nullptr;
}

static auto missing_query(HMODULE /*ntdll*/) -> collection_detail::native_query
{
    SetLastError(ERROR_PROC_NOT_FOUND);
    return nullptr;
}

static constexpr windows_failure missing_export{.operation = windows_operation::resolve_export,
                                                .error = ERROR_PROC_NOT_FOUND};
static constexpr auto cause = "GetProcAddress(NtQuerySystemInformation) failed (Windows error 127)";
static constexpr auto warning = "warning: GetProcAddress(NtQuerySystemInformation) failed (Windows error 127). Tool "
                                "Help supplied the process list without memory measurements.\n";

static auto capture_command(collection_result result, command_output destination)
{
    struct command_result
    {
        int status;
        std::string error;
        std::string output;
    };

    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    const auto status = run_command(std::move(result), destination);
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

static void expect_failure(windows_failure fallback, const std::string& diagnostic)
{
    const auto [status, error, output] =
        capture_command(std::unexpected(collection_failure{.native = missing_export, .fallback = fallback}), {});
    EXPECT_NE(status, 0);
    EXPECT_TRUE(output.empty());
    EXPECT_EQ(error, std::string(cause) + "\n" + diagnostic);
}

static void expect_rejected_entry(collection_detail::tool_help api, windows_operation operation, DWORD code)
{
    const auto result = collection_detail::collect_processes({.resolve = missing_query, .fallback = api});
    ASSERT_FALSE(result);
    const auto failure = std::get<windows_failure>(result.error().fallback);
    EXPECT_EQ(failure.operation, operation);
    EXPECT_EQ(failure.error, code);
    expect_closed_snapshot();
}

static auto fail_capture(DWORD /*flags*/, DWORD /*pid*/) -> HANDLE
{
    SetLastError(ERROR_ACCESS_DENIED);
    return INVALID_HANDLE_VALUE;
}

static void expect_native_failure(capture_failure native, const std::string& message)
{
    constexpr windows_failure denied{.operation = windows_operation::create_snapshot, .error = ERROR_ACCESS_DENIED};
    const auto [status, error, output] =
        capture_command(std::unexpected(collection_failure{.native = native, .fallback = denied}), {});
    EXPECT_NE(status, 0);
    EXPECT_TRUE(output.empty());
    EXPECT_EQ(error, message + "\nCreateToolhelp32Snapshot failed (Windows error 5)\n");
}

TEST(command, distinguishes_missing_module_from_missing_export)
{
    expect_native_failure(windows_failure{.operation = windows_operation::lookup_module, .error = ERROR_MOD_NOT_FOUND},
                          "GetModuleHandleW(ntdll.dll) failed (Windows error 126)");
}

TEST(command, reports_native_limits)
{
    constexpr auto mismatch = static_cast<std::int32_t>(0xc0000004UL);
    expect_native_failure(native_failure{.operation = native_operation::capacity_limit, .status = mismatch},
                          "NtQuerySystemInformation exceeded 64 MiB (NTSTATUS 0xc0000004)");
    expect_native_failure(native_failure{.operation = native_operation::retry_exhaustion, .status = mismatch},
                          "NtQuerySystemInformation exhausted eight attempts (NTSTATUS 0xc0000004)");
}

TEST(command, reports_invalid_native_records)
{
    using enum validation_error;
    expect_native_failure(invalid_result_length, "invalid native result length");
    expect_native_failure(truncated_record, "truncated native process record");
    expect_native_failure(invalid_offset, "invalid native record offset");
    expect_native_failure(invalid_thread_count, "invalid native thread count");
    expect_native_failure(invalid_name_range, "invalid native executable name range");
}

TEST(command, reports_name_conversion_failure)
{
    expect_failure({.operation = windows_operation::convert_name, .error = ERROR_NO_UNICODE_TRANSLATION},
                   "WideCharToMultiByte failed (Windows error 1113)\n");
}

TEST(command, reports_failed_capture)
{
    expect_failure({.operation = windows_operation::create_snapshot, .error = ERROR_ACCESS_DENIED},
                   "CreateToolhelp32Snapshot failed (Windows error 5)\n");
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
    expect_failure({.operation = windows_operation::first_entry, .error = ERROR_NO_MORE_FILES},
                   "Process32FirstW failed (Windows error 18)\n");
    expect_failure({.operation = windows_operation::first_entry, .error = ERROR_INVALID_HANDLE},
                   "Process32FirstW failed (Windows error 6)\n");
}

static auto first_row(HANDLE /*snapshot*/, PROCESSENTRY32W* entry) -> BOOL
{
    entry->th32ProcessID = 2;
    std::ranges::copy(L"brief.exe", std::begin(entry->szExeFile));
    return TRUE;
}

TEST(collection, rejects_failed_first_entry_and_discards_partial_lists)
{
    using enum windows_operation;
    expect_rejected_entry({.capture = test_handle, .first = fail_entry<ERROR_NO_MORE_FILES>}, first_entry,
                          ERROR_NO_MORE_FILES);
    expect_rejected_entry({.capture = test_handle, .first = fail_entry<ERROR_INVALID_HANDLE>}, first_entry,
                          ERROR_INVALID_HANDLE);
    expect_rejected_entry({.capture = test_handle, .first = first_row, .next = fail_entry<ERROR_INVALID_HANDLE>},
                          next_entry, ERROR_INVALID_HANDLE);
}

TEST(command, reports_failed_next_entry)
{
    expect_failure({.operation = windows_operation::next_entry, .error = ERROR_INVALID_HANDLE},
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

static auto idle_entry(HANDLE /*snapshot*/, PROCESSENTRY32W* /*entry*/) -> BOOL
{
    return TRUE;
}

TEST(collection, names_an_unnamed_idle_process)
{
    const auto result = collection_detail::collect_processes(
        {.get_module = missing_module,
         .fallback = {.capture = test_handle, .first = &idle_entry, .next = fail_entry<ERROR_NO_MORE_FILES>}});
    ASSERT_TRUE(result);
    constexpr windows_failure missing{.operation = windows_operation::lookup_module, .error = ERROR_MOD_NOT_FOUND};
    EXPECT_EQ(result->cause, capture_failure{missing});
    const auto& rows = result->rows;
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows.front().info.executable, "[System Process]");
}

TEST(collection, owns_names_after_entry_reuse_and_closes_the_snapshot)
{
    const auto result = collection_detail::collect_processes(
        {.resolve = missing_query, .fallback = {.capture = test_handle, .first = first_row, .next = &next_row}});
    ASSERT_TRUE(result);
    expect_closed_snapshot();
    EXPECT_EQ(result->cause, capture_failure{missing_export});
    const auto& rows = result->rows;
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_TRUE(std::ranges::any_of(
        rows, [](const auto& row) -> bool { return row.info.pid == 2 && row.info.executable == "brief.exe"; },
        std::identity{}));
    EXPECT_TRUE(std::ranges::any_of(
        rows, [](const auto& row) -> bool { return row.info.pid == 1 && row.info.executable == "other.exe"; },
        std::identity{}));
}

TEST(command, prints_owned_fallback_rows)
{
    collected_snapshot snapshot{.rows = {}, .cause = missing_export};
    snapshot.rows.push_back({.info = {.pid = 2, .executable = "brief.exe"}});
    snapshot.rows.push_back({.info = {.pid = 1, .executable = "other.exe"}});
    const auto [status, error, output] = capture_command(std::move(snapshot), {});
    EXPECT_EQ(status, 0);
    EXPECT_EQ(error, warning);
    EXPECT_EQ(output, "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n         1                N/A   "
                      "               N/A  other.exe\n         2                N/A                  N/A  brief.exe\n");
}

TEST(process_table, preserves_unicode_and_escapes_row_and_terminal_controls)
{
    const std::string name = "é漢🌍\t\r\n\x{1b}\x{1f}\x{7f}\u{80}\u{85}\u{9f}\u{2028}\u{2029}.exe";
    process_rows rows;
    rows.push_back({.info = {.pid = 2, .executable = name}});
    EXPECT_EQ(process_table(std::move(rows)),
              "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n         2                N/A           "
              "       N/A  "
              "é漢🌍\\u0009\\u000d\\u000a\\u001b\\u001f\\u007f\\u0080\\u0085\\u009f\\u2028\\u2029.exe\n");
}

static auto unicode_row(HANDLE /*snapshot*/, PROCESSENTRY32W* entry) -> BOOL
{
    entry->th32ProcessID = 2;
    std::ranges::copy(L"é漢🌍\x{D800}\t\x{DC00}\u{85}\u{2028}.exe", std::begin(entry->szExeFile));
    return TRUE;
}

static auto unicode_query(HMODULE /*ntdll*/) -> collection_detail::native_query
{
    return [](SYSTEM_INFORMATION_CLASS, auto* buffer, ULONG, ULONG* used) -> NTSTATUS {
        auto* row = std::construct_at(static_cast<test_record*>(buffer));
        populate(*row, 2, L"é漢🌍\x{D800}\t\x{DC00}\u{85}\u{2028}.exe");
        row->header.PrivatePageCount = 1;
        *used = sizeof(test_record);
        return 0;
    };
}

static auto zero_memory_query(HMODULE /*ntdll*/) -> collection_detail::native_query
{
    return [](SYSTEM_INFORMATION_CLASS, auto* buffer, ULONG, ULONG* used) -> NTSTATUS {
        using records = std::array<SYSTEM_PROCESS_INFORMATION, 2>;
        auto* rows = std::construct_at(static_cast<records*>(buffer));
        rows->front().NextEntryOffset = sizeof(SYSTEM_PROCESS_INFORMATION);
        rows->back().WorkingSetSize = 1;
        *used = sizeof(records);
        return 0;
    };
}

static auto has_memory(const process_row& row) -> bool
{
    return row.memory.has_value();
}

TEST(collection, returns_memory_for_every_native_row_and_no_cause)
{
    const auto native = collection_detail::collect_processes({.resolve = zero_memory_query});
    ASSERT_TRUE(native);
    EXPECT_FALSE(native->cause);
    EXPECT_EQ(native->rows.size(), 2U);
    EXPECT_TRUE(std::ranges::all_of(native->rows, has_memory, std::identity{}));
}

TEST(collection, returns_a_cause_and_no_memory_for_any_fallback_row)
{
    const auto fallback = collection_detail::collect_processes(
        {.resolve = missing_query, .fallback = {.capture = test_handle, .first = first_row, .next = &next_row}});
    ASSERT_TRUE(fallback);
    EXPECT_TRUE(fallback->cause);
    EXPECT_EQ(fallback->rows.size(), 2U);
    EXPECT_TRUE(std::ranges::none_of(fallback->rows, has_memory, std::identity{}));
}

TEST(composition, prints_measured_rows_without_warning)
{
    const auto [status, error, output] =
        capture_command(collection_detail::collect_processes({.resolve = unicode_query}), {});
    EXPECT_EQ(status, 0);
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(output,
              "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n"
              "         2               0.00                <0.01  é漢🌍\u{fffd}\\u0009\u{fffd}\\u0085\\u2028.exe\n");
}

static auto unicode_snapshot(bool has_measurements) -> collection_result
{
    collected_snapshot snapshot;
    snapshot.rows.push_back({.info = {.pid = 2, .executable = "é漢🌍\u{fffd}\t\u{fffd}\u{85}\u{2028}.exe"}});
    if (has_measurements)
    {
        snapshot.rows.front().memory = process_memory{.working_set = 0, .private_bytes = 1};
    }
    else
    {
        snapshot.cause = missing_export;
    }
    return snapshot;
}

static void print_unicode(int destination, bool has_measurements)
{
    with_stdout(destination, [has_measurements] {
        testing::internal::CaptureStderr();
        EXPECT_EQ(run_command(unicode_snapshot(has_measurements), {}), 0);
        EXPECT_EQ(testing::internal::GetCapturedStderr(), has_measurements ? "" : warning);
    });
}

static constexpr unsigned buffer_size = 4096;

static void check_unicode(int source, bool has_measurements)
{
    std::array<char, buffer_size> bytes{};
    const int count = _read(source, bytes.data(), buffer_size);
    ASSERT_GT(count, 0);
    const std::string_view output{bytes.data(), static_cast<std::size_t>(count)};
    const std::string_view newline = output.ends_with("\r\n") ? "\r\n" : "\n";
    const std::string_view columns =
        has_measurements ? "               0.00                <0.01  " : "                N/A                  N/A  ";
    EXPECT_EQ(output, std::format("       PID  Working Set (MiB)  Private Bytes (MiB)  Executable{0}         "
                                  "2{1}é漢🌍\u{fffd}\\u0009\u{fffd}\\u0085\\u2028.exe{0}",
                                  newline, columns));
    EXPECT_EQ(_read(source, bytes.data(), buffer_size), 0);
}

static void redirect_to_file(bool has_measurements)
{
    unique_descriptor file;
    const auto name = std::format("snapshot-{}.tmp", _getpid());
    ASSERT_EQ(_sopen_s(file.put(), name.c_str(), _O_CREAT | _O_EXCL | _O_RDWR | _O_TEMPORARY | _O_TEXT, _SH_DENYRW,
                       _S_IREAD | _S_IWRITE),
              0);
    ASSERT_NO_FATAL_FAILURE(print_unicode(file.get(), has_measurements));
    ASSERT_NE(_setmode(file.get(), _O_BINARY), -1);
    ASSERT_EQ(_lseek(file.get(), 0, SEEK_SET), 0);
    check_unicode(file.get(), has_measurements);
}

TEST(command, redirects_unicode_to_file)
{
    redirect_to_file(false);
    redirect_to_file(true);
}

TEST(command, redirects_unicode_to_pipe)
{
    for (const bool has_measurements : {false, true})
    {
        std::array<int, 2> ends{};
        ASSERT_EQ(_pipe(ends.data(), buffer_size, _O_BINARY), 0);
        const unique_descriptor reader{ends.front()};
        unique_descriptor writer{ends.back()};
        ASSERT_NO_FATAL_FAILURE(print_unicode(writer.get(), has_measurements));
        writer.reset(-1);
        check_unicode(reader.get(), has_measurements);
    }
}

static auto pipe_error() -> std::system_error
{
    return {std::make_error_code(std::errc::broken_pipe), "pipe closed"};
}

[[noreturn]] static void broken_pipe(std::string_view /*table*/)
{
    throw pipe_error();
}

static auto unexpected_flush(std::FILE* /*stream*/) -> int
{
    ADD_FAILURE() << "flush after print failure";
    return 0;
}

TEST(command, reports_print_failure_without_flushing)
{
    for (const bool has_measurements : {false, true})
    {
        const std::string prefix = has_measurements ? "" : warning;

        const auto [status, error, output] =
            capture_command(unicode_snapshot(has_measurements), {.print = &broken_pipe, .flush = &unexpected_flush});
        EXPECT_TRUE(output.empty());
        EXPECT_NE(status, 0);
        EXPECT_EQ(error, prefix + "print failed: " + pipe_error().what() + "\n");
    }
}

static auto full_disk(std::FILE* stream) -> int
{
    EXPECT_EQ(stream, stdout);
    errno = ENOSPC;
    return EOF;
}

TEST(command, reports_failed_final_stdout_flush)
{
    for (const bool has_measurements : {false, true})
    {
        const std::string prefix = has_measurements ? "" : warning;

        const auto [status, error, output] = capture_command(unicode_snapshot(has_measurements), {.flush = &full_disk});
        EXPECT_NE(status, 0);
        EXPECT_EQ(error, prefix + "flush failed (errno " + std::to_string(ENOSPC) + ")\n");
        EXPECT_TRUE(output.contains(has_measurements ? "<0.01" : "N/A"));
    }
}

static auto corrupt_query(HMODULE /*ntdll*/) -> collection_detail::native_query
{
    return [](SYSTEM_INFORMATION_CLASS, auto* buffer, ULONG, ULONG* used) -> NTSTATUS {
        using records = std::array<SYSTEM_PROCESS_INFORMATION, 2>;
        auto* rows = std::construct_at(static_cast<records*>(buffer));
        rows->front().NextEntryOffset = sizeof(SYSTEM_PROCESS_INFORMATION);
        rows->back().UniqueProcessId = INVALID_HANDLE_VALUE;
        *used = sizeof(records);
        return 0;
    };
}

TEST(composition, discards_all_native_rows_before_fresh_fallback)
{
    const auto [status, error, output] = capture_command(
        collection_detail::collect_processes(
            {.resolve = corrupt_query,
             .fallback = {.capture = test_handle, .first = unicode_row, .next = fail_entry<ERROR_NO_MORE_FILES>}}),
        {});
    EXPECT_EQ(status, 0);
    EXPECT_EQ(error,
              "warning: native PID out of range. Tool Help supplied the process list without memory measurements.\n");
    EXPECT_EQ(output,
              "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n"
              "         2                N/A                  N/A  é漢🌍\u{fffd}\\u0009\u{fffd}\\u0085\\u2028.exe\n");
    expect_closed_snapshot();
}

static auto denied_query(SYSTEM_INFORMATION_CLASS /*kind*/, auto* /*buffer*/, ULONG /*capacity*/, ULONG* /*used*/)
    -> NTSTATUS
{
    constexpr auto access_denied = static_cast<NTSTATUS>(0xc0000022UL);
    return access_denied;
}

TEST(composition, reports_query_status_and_tool_help_error)
{
    const auto denied = [](HMODULE) -> collection_detail::native_query { return denied_query; };
    const auto [status, error, output] = capture_command(
        collection_detail::collect_processes({.resolve = denied, .fallback = {.capture = fail_capture}}), {});
    EXPECT_NE(status, 0);
    EXPECT_TRUE(output.empty());
    EXPECT_EQ(error,
              "NtQuerySystemInformation (NTSTATUS 0xc0000022)\nCreateToolhelp32Snapshot failed (Windows error 5)\n");
}
