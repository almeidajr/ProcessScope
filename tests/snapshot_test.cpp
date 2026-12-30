#include "capture_failure.h"
#include "captured_command.h"
#include "collection.h"
#include "command.h"
#include "redirected_stdout.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include "table.h"
#include <gtest/gtest.h>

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
#include <locale>
#include <process.h>
#include <stop_token>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <system_error>
#include <utility>
#include <wil/resource.h>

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

static constexpr windows_failure missing_export{.operation = windows_operation::resolve_export,
                                                .error = ERROR_PROC_NOT_FOUND};
static constexpr auto warning = "warning: GetProcAddress(NtQuerySystemInformation) failed (Windows error 127). Tool "
                                "Help supplied the process list without memory measurements.\n";

static auto capture_snapshot(collection_result result, output_failure failure) -> command_result
{
    const std::array script{attempt{.result = std::move(result)}};
    auto session = make_session(script);
    return capture_command({}, session, failure);
}

TEST(command, prints_both_failures_when_no_process_list_is_available)
{
    const auto [status, error, output] =
        capture_snapshot(std::unexpected(collection_failure{.native = denied, .fallback = no_snapshot}), {});
    EXPECT_NE(status, 0);
    EXPECT_TRUE(output.empty());
    EXPECT_EQ(error,
              "NtQuerySystemInformation (NTSTATUS 0xffffffff)\nCreateToolhelp32Snapshot failed (Windows error 5)\n");
}

TEST(command, prints_owned_fallback_rows)
{
    collected_snapshot snapshot{.rows = {}, .cause = missing_export};
    snapshot.rows.push_back({.info = {.pid = 2, .executable = "brief.exe"}});
    snapshot.rows.push_back({.info = {.pid = 1, .executable = "other.exe"}});
    const auto [status, error, output] = capture_snapshot(std::move(snapshot), {});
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
        EXPECT_EQ(run_command({}, std::stop_source{}, {},
                              {.capture = [has_measurements] { return unicode_snapshot(has_measurements); }}),
                  0);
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

TEST(command, reports_print_failure_without_flushing)
{
    for (const bool has_measurements : {false, true})
    {
        const std::string prefix = has_measurements ? "" : warning;

        const auto [status, error, output] =
            capture_snapshot(unicode_snapshot(has_measurements), output_failure::print);
        EXPECT_TRUE(output.empty());
        EXPECT_NE(status, 0);
        EXPECT_EQ(error, prefix + "print failed: " + pipe_error().what() + "\n");
    }
}

TEST(command, reports_failed_final_stdout_flush)
{
    for (const bool has_measurements : {false, true})
    {
        const std::string prefix = has_measurements ? "" : warning;

        const auto [status, error, output] =
            capture_snapshot(unicode_snapshot(has_measurements), output_failure::flush);
        EXPECT_NE(status, 0);
        EXPECT_EQ(error, prefix + "flush failed (errno " + std::to_string(ENOSPC) + ")\n");
        EXPECT_TRUE(output.contains(has_measurements ? "<0.01" : "N/A"));
    }
}
