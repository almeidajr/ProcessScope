#include "capture_failure.h"
#include "captured_command.h"
#include "collection.h"
#include "command.h"
#include "redirected_stdout.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <corecrt_io.h>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <expected>
#include <fcntl.h>
#include <format>
#include <locale>
#include <new>
#include <ranges>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#include <wil/resource.h>

using namespace std::chrono_literals;

static constexpr native_failure denied{.operation = native_operation::query, .status = -1};
static constexpr windows_failure no_snapshot{.operation = windows_operation::create_snapshot, .error = 5};
static constexpr std::array monitor{"--monitor"};
static constexpr unsigned pipe_capacity = 4096;

// Converts through the C runtime, independently of the standard library's time zone database.
static auto local_time(std::chrono::seconds since_start, std::string_view fraction) -> std::string
{
    const auto time = std::chrono::system_clock::to_time_t(session_wall_start + since_start);
    std::tm local{};
    EXPECT_EQ(localtime_s(&local, &time), 0);
    return std::format("{:02}:{:02}:{:02}.{}", local.tm_hour, local.tm_min, local.tm_sec, fraction);
}

static auto snapshot_of(std::string name) -> measured_snapshot
{
    constexpr auto two_digit_pid = 10U;
    constexpr auto one_digit_pid = 9U;
    constexpr auto mebibyte = 1048576U;
    measured_snapshot snapshot;
    snapshot.rows.push_back({.info = {.pid = two_digit_pid, .executable = std::move(name)},
                             .memory = {.working_set = mebibyte, .private_bytes = 1}});
    snapshot.rows.push_back(
        {.info = {.pid = one_digit_pid, .executable = "b\t.exe"}, .memory = {.working_set = 0, .private_bytes = 0}});
    return snapshot;
}

TEST(monitor_command, prints_each_outcome_and_keeps_diagnostics_on_stderr)
{
    const auto previous = std::locale::global(std::locale("de-DE", std::locale::all));
    const auto restore = wil::scope_exit([&previous] { std::locale::global(previous); });
    listed_processes listed;
    listed.push_back({.pid = 4, .executable = "System"});
    const std::array script{
        attempt{.result = snapshot_of("a.exe")},
        attempt{.result = fallback_snapshot{listed, denied}, .capture = 2600us},
        attempt{.result = std::unexpected(collection_failure{.native = denied, .fallback = no_snapshot})}};
    auto session = make_session(script);
    const auto [status, error, output] = capture_command(monitor, session, {});
    EXPECT_EQ(status, 0);
    EXPECT_EQ(output, std::format("Observation 1 | {} | N/A | Successful\n"
                                  "Change         PID     CPU  Working Set (MiB)  Private Bytes (MiB)  Name\n"
                                  "                 9     N/A               0.00                 0.00  b\\u0009.exe\n"
                                  "                10     N/A               1.00                <0.01  a.exe\n"
                                  "Observation 2 | {} | 1003 ms | Degraded\n"
                                  "Change         PID     CPU  Working Set (MiB)  Private Bytes (MiB)  Name\n"
                                  "+                4     N/A                N/A                  N/A  System\n"
                                  "−                9     N/A                N/A                  N/A  b\\u0009.exe\n"
                                  "−               10     N/A                N/A                  N/A  a.exe\n"
                                  "Observation 3 | {} | 997 ms | Failed\n",
                                  local_time(0s, "007"), local_time(1s, "009"), local_time(2s, "007")));
    EXPECT_EQ(error, "warning: NtQuerySystemInformation (NTSTATUS 0xffffffff). Tool Help supplied the process list "
                     "without memory measurements.\n"
                     "warning: NtQuerySystemInformation (NTSTATUS 0xffffffff). CreateToolhelp32Snapshot failed "
                     "(Windows error 5). No process list is available.\n");
}

TEST(monitor_command, marks_each_change_and_prints_a_departure_before_the_arrival_that_reused_its_pid)
{
    constexpr auto reused_pid = 8U;
    constexpr auto last_pid = 12U;
    constexpr auto quarter_percent = 25'000;
    measured_snapshot before;
    before.rows.push_back({.info = {.pid = last_pid, .executable = "last.exe"}});
    before.rows.push_back({.info = {.pid = reused_pid, .executable = "old\n.exe"}, .creation_time = 1});
    before.rows.push_back(
        {.info = {.pid = 4, .executable = "System"}, .creation_time = 1, .user_time = 0, .kernel_time = 0});
    before.rows.push_back({.info = {.pid = 0, .executable = "Idle"}});
    measured_snapshot after;
    after.rows.push_back({.info = {.pid = UINT32_MAX, .executable = "new.exe"}, .creation_time = 2});
    after.rows.push_back({.info = {.pid = reused_pid, .executable = "old\n.exe"}, .creation_time = 2});
    after.rows.push_back({.info = {.pid = 0, .executable = "Idle"}});
    after.rows.push_back({.info = {.pid = 4, .executable = "System"},
                          .creation_time = 1,
                          .user_time = quarter_percent,
                          .kernel_time = 0});
    const std::array script{attempt{.result = before}, attempt{.result = after}};
    auto session = make_session(script);
    const auto [status, error, output] = capture_command(monitor, session, {});
    EXPECT_EQ(status, 0);
    EXPECT_EQ(error, "");
    EXPECT_TRUE(output.ends_with(" | 1000 ms | Successful\n"
                                 "Change         PID     CPU  Working Set (MiB)  Private Bytes (MiB)  Name\n"
                                 "?                0     N/A               0.00                 0.00  Idle\n"
                                 "                 4    0.3%               0.00                 0.00  System\n"
                                 "−                8     N/A                N/A                  N/A  old\\u000a.exe\n"
                                 "+                8     N/A               0.00                 0.00  old\\u000a.exe\n"
                                 "−               12     N/A                N/A                  N/A  last.exe\n"
                                 "+       4294967295     N/A               0.00                 0.00  new.exe\n"))
        << output;
}

// The outcomes named by the observation lines, in order.
static auto printed_outcomes(std::string_view output) -> std::string
{
    std::string outcomes;
    for (const auto range : std::views::split(output, '\n'))
    {
        const std::string_view line{range};
        for (const std::string_view outcome : {" | Successful", " | Degraded", " | Failed"})
        {
            if (line.starts_with("Observation ") && line.ends_with(outcome))
            {
                outcomes += outcome;
            }
        }
    }
    return outcomes;
}

TEST(monitor_command, warns_once_per_problem_while_printing_every_observation)
{
    const attempt failed{.result = std::unexpected(collection_failure{.native = denied, .fallback = no_snapshot})};
    const std::array script{failed, failed, attempt{.result = fallback_snapshot{listed_processes{}, denied}}, attempt{},
                            attempt{}};
    auto session = make_session(script);
    const auto [status, error, output] = capture_command(monitor, session, {});
    EXPECT_EQ(status, 0);
    EXPECT_EQ(printed_outcomes(output), " | Failed | Failed | Degraded | Successful | Successful");
    EXPECT_FALSE(output.contains("warning")) << output;
    EXPECT_FALSE(output.contains("recovered")) << output;
    EXPECT_EQ(error, "warning: NtQuerySystemInformation (NTSTATUS 0xffffffff). CreateToolhelp32Snapshot failed "
                     "(Windows error 5). No process list is available.\n"
                     "warning: NtQuerySystemInformation (NTSTATUS 0xffffffff). Tool Help supplied the process list "
                     "without memory measurements.\n"
                     "Native collection recovered.\n");
}

static auto open_pipe() -> std::pair<unique_descriptor, unique_descriptor>
{
    std::array<int, 2> ends{};
    EXPECT_EQ(_pipe(ends.data(), pipe_capacity, _O_BINARY), 0);
    return {unique_descriptor{ends.front()}, unique_descriptor{ends.back()}};
}

static auto read_available(int source) -> std::string
{
    std::array<char, pipe_capacity> bytes{};
    const int count = _read(source, bytes.data(), pipe_capacity);
    EXPECT_GT(count, 0);
    return {bytes.data(), static_cast<std::size_t>(count)};
}

TEST(monitor_command, pipes_plain_utf8_flushed_after_each_observation)
{
    const auto [reader, writer] = open_pipe();
    const std::array script{attempt{.result = snapshot_of("é漢🌍.exe")}, attempt{.result = snapshot_of("second.exe")}};
    auto session = make_session(script);
    auto api = scripted_api(session);
    std::vector<std::string> received;
    // The engine waits after each delivery, so reading here blocks if an observation was not flushed.
    api.wait = [&received, &reader, wait = api.wait](const std::stop_token& token,
                                                     std::chrono::steady_clock::time_point start) {
        received.push_back(read_available(reader.get()));
        wait(token, start);
    };
    with_stdout(writer.get(), [&session, &api] { EXPECT_EQ(run_command(monitor, session.cancellation, {}, api), 0); });
    ASSERT_EQ(received.size(), 2U);
    EXPECT_TRUE(received.front().starts_with("Observation 1 | "));
    EXPECT_TRUE(received.front().contains("  é漢🌍.exe"));
    EXPECT_TRUE(received.back().starts_with("Observation 2 | "));
}

[[noreturn]] static void broken_pipe(std::string_view /*table*/)
{
    throw std::system_error{std::make_error_code(std::errc::broken_pipe), "pipe closed"};
}

static auto full_disk(std::FILE* /*stream*/) -> int
{
    errno = ENOSPC;
    return EOF;
}

static void expect_output_failure(command_output destination, const std::string& prefix)
{
    const std::array script{attempt{}, attempt{}};
    auto session = make_session(script);
    const auto [status, error, output] = capture_command(monitor, session, destination);
    EXPECT_NE(status, 0);
    EXPECT_TRUE(error.starts_with(prefix)) << error;
    EXPECT_EQ(session.capture_starts.size(), 1U);
}

TEST(monitor_command, stops_with_an_error_when_output_fails)
{
    expect_output_failure({.print = &broken_pipe}, "print failed: pipe closed");
    expect_output_failure({.flush = &full_disk}, std::format("flush failed (errno {})\n", ENOSPC));
}

static void expect_engine_error(const monitoring_api& api, const std::string& prefix)
{
    testing::internal::CaptureStderr();
    const auto status = run_command(monitor, std::stop_source{}, {}, api);
    const auto error = testing::internal::GetCapturedStderr();
    EXPECT_TRUE(error.starts_with(prefix)) << error;
    EXPECT_NE(status, 0);
}

TEST(monitor_command, reports_an_unrecoverable_engine_error)
{
    expect_engine_error({.capture = [] -> collection_result {
                            throw std::system_error{std::make_error_code(std::errc::io_error), "capture"};
                        }},
                        "monitoring stopped: capture");
    expect_engine_error({.capture = [] -> collection_result { throw std::bad_alloc{}; }},
                        "monitoring stopped by an unexpected error\n");
}

// Joins the CPU cells, six characters each, for processes that used these ticks in one second of one processor.
static auto printed_usage(std::span<const std::int64_t> ticks) -> std::string
{
    measured_snapshot before;
    measured_snapshot after;
    for (const auto& [pid, busy] : std::views::zip(std::views::iota(1U), ticks))
    {
        measured_process row{
            .info = {.pid = pid, .executable = ""}, .creation_time = 1, .user_time = 0, .kernel_time = 0};
        before.rows.push_back(row);
        row.user_time = busy;
        after.rows.push_back(row);
    }
    const std::array script{attempt{.result = before}, attempt{.result = after}};
    auto session = make_session(script);
    const auto output = capture_command(monitor, session, {}).output;
    // Each observation starts with its own line and the headings.
    const auto first_row = static_cast<std::ptrdiff_t>(ticks.size() + 4);
    std::string usage;
    for (const auto line : output | std::views::split('\n') | std::views::drop(first_row) |
                               std::views::take(static_cast<std::ptrdiff_t>(ticks.size())))
    {
        constexpr std::size_t column = 20;
        constexpr std::size_t width = 6;
        usage += std::string_view{line}.substr(column, width);
    }
    return usage;
}

TEST(monitor_command, rounds_cpu_usage_to_one_decimal_in_every_locale)
{
    const auto previous = std::locale::global(std::locale("de-DE", std::locale::all));
    const auto restore = wil::scope_exit([&previous] { std::locale::global(previous); });
    constexpr auto ticks = std::to_array<std::int64_t>(
        {0, 1, 9'999, 10'000, 14'999, 15'000, 25'000, 9'994'999, 9'995'000, 10'100'000, 10'100'001});
    EXPECT_EQ(printed_usage(ticks), "  0.0% <0.1% <0.1%  0.1%  0.1%  0.2%  0.3% 99.9%100.0%100.0%   N/A");
}

TEST(monitor_command, rounds_every_cpu_usage_tie_up)
{
    constexpr auto ticks_per_tenth = 10'000;
    constexpr auto tenths_in_full = 1'000;
    std::vector<std::int64_t> ticks;
    std::string expected;
    const auto cell = [](int tenths) {
        constexpr auto tenths_per_percent = 10;
        return std::format("{:>6}", std::format("{}.{}%", tenths / tenths_per_percent, tenths % tenths_per_percent));
    };
    for (const auto tenths : std::views::iota(1, tenths_in_full))
    {
        const auto tie = (tenths * ticks_per_tenth) + (ticks_per_tenth / 2);
        ticks.push_back(tie - 1);
        ticks.push_back(tie);
        expected += cell(tenths) + cell(tenths + 1);
    }
    EXPECT_EQ(printed_usage(ticks), expected);
}

TEST(command, prints_one_snapshot_without_arguments)
{
    const std::array script{attempt{.result = snapshot_of("a.exe")}};
    auto session = make_session(script);
    const auto [status, error, output] = capture_command({}, session, {});
    EXPECT_EQ(status, 0);
    EXPECT_EQ(error, "");
    EXPECT_EQ(output, "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n"
                      "         9               0.00                 0.00  b\\u0009.exe\n"
                      "        10               1.00                <0.01  a.exe\n");
    EXPECT_EQ(session.capture_starts.size(), 1U);
}
