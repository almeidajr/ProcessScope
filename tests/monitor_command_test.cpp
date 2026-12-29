#include "capture_failure.h"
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
#include <cstdio>
#include <ctime>
#include <expected>
#include <fcntl.h>
#include <format>
#include <locale>
#include <ranges>
#include <span>
#include <stdexcept>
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

static auto capture_command(std::span<const char* const> arguments, scripted_session& session,
                            command_output destination)
{
    struct command_result
    {
        int status;
        std::string error;
        std::string output;
    };

    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    const auto status = run_command(arguments, session.cancellation, destination, scripted_api(session));
    return command_result{.status = status,
                          .error = testing::internal::GetCapturedStderr(),
                          .output = testing::internal::GetCapturedStdout()};
}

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
    const auto restore = wil::scope_exit([&] -> void { std::locale::global(previous); });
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
                                  "       PID  Working Set (MiB)  Private Bytes (MiB)  Name\n"
                                  "         9               0.00                 0.00  b\\u0009.exe\n"
                                  "        10               1.00                <0.01  a.exe\n"
                                  "Observation 2 | {} | 1003 ms | Degraded\n"
                                  "       PID  Working Set (MiB)  Private Bytes (MiB)  Name\n"
                                  "         4                N/A                  N/A  System\n"
                                  "Observation 3 | {} | 997 ms | Failed\n",
                                  local_time(0s, "007"), local_time(1s, "009"), local_time(2s, "007")));
    EXPECT_EQ(error, "warning: NtQuerySystemInformation (NTSTATUS 0xffffffff). Tool Help supplied the process list "
                     "without memory measurements.\n"
                     "warning: NtQuerySystemInformation (NTSTATUS 0xffffffff). CreateToolhelp32Snapshot failed "
                     "(Windows error 5). No process list is available.\n");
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
    api.wait = [&, wait = api.wait](const std::stop_token& token, std::chrono::steady_clock::time_point start) -> void {
        received.push_back(read_available(reader.get()));
        wait(token, start);
    };
    with_stdout(writer.get(), [&] -> void { EXPECT_EQ(run_command(monitor, session.cancellation, {}, api), 0); });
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

TEST(monitor_command, reports_an_unrecoverable_engine_error)
{
    testing::internal::CaptureStderr();
    const auto status = run_command(monitor, std::stop_source{}, {},
                                    {.capture = [] -> collection_result { throw std::runtime_error{"out of luck"}; }});
    EXPECT_EQ(testing::internal::GetCapturedStderr(), "monitoring stopped: out of luck\n");
    EXPECT_NE(status, 0);
}

static void expect_rejected(std::span<const char* const> arguments)
{
    scripted_session session;
    const auto [status, error, output] = capture_command(arguments, session, {});
    EXPECT_NE(status, 0);
    EXPECT_EQ(error, "Unrecognized arguments.\nUsage: ProcessScope.exe [--monitor]\n");
    EXPECT_EQ(output, "");
    EXPECT_TRUE(session.capture_starts.empty());
}

TEST(command, rejects_unrecognized_arguments_without_capturing)
{
    for (const auto* argument : {"", "--monitr", "--Monitor", "monitor"})
    {
        expect_rejected(std::array{argument});
    }
    expect_rejected(std::array{"--monitor", "extra"});
    expect_rejected(std::array{"--monitor", "--monitor"});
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
