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

static auto snapshot_of(std::string name) -> collected_snapshot
{
    constexpr auto two_digit_pid = 10U;
    constexpr auto one_digit_pid = 9U;
    constexpr auto mebibyte = 1048576U;
    collected_snapshot snapshot;
    snapshot.rows.push_back({.info = {.pid = two_digit_pid, .executable = std::move(name)},
                             .memory = process_memory{.working_set = mebibyte, .private_bytes = 1}});
    snapshot.rows.push_back({.info = {.pid = one_digit_pid, .executable = "b\t.exe"},
                             .memory = process_memory{.working_set = 0, .private_bytes = 0}});
    return snapshot;
}

TEST(monitor_command, prints_each_outcome_and_keeps_diagnostics_on_stderr)
{
    const auto previous = std::locale::global(std::locale("de-DE", std::locale::all));
    const auto restore = wil::scope_exit([&previous] { std::locale::global(previous); });
    collected_snapshot listed{.rows = {}, .cause = denied};
    listed.rows.push_back({.info = {.pid = 4, .executable = "System"}});
    const std::array script{
        attempt{.result = snapshot_of("a.exe")}, attempt{.result = listed, .capture = 2600us},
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
    collected_snapshot before;
    before.rows.push_back({.info = {.pid = last_pid, .executable = "last.exe"}, .memory = process_memory{}});
    before.rows.push_back(
        {.info = {.pid = reused_pid, .executable = "old\n.exe"}, .memory = process_memory{}, .creation_time = 1});
    before.rows.push_back({.info = {.pid = 4, .executable = "System"},
                           .memory = process_memory{},
                           .creation_time = 1,
                           .user_time = 0,
                           .kernel_time = 0});
    before.rows.push_back({.info = {.pid = 0, .executable = "Idle"}, .memory = process_memory{}});
    collected_snapshot after;
    after.rows.push_back(
        {.info = {.pid = UINT32_MAX, .executable = "new.exe"}, .memory = process_memory{}, .creation_time = 2});
    after.rows.push_back(
        {.info = {.pid = reused_pid, .executable = "old\n.exe"}, .memory = process_memory{}, .creation_time = 2});
    after.rows.push_back({.info = {.pid = 0, .executable = "Idle"}, .memory = process_memory{}});
    after.rows.push_back({.info = {.pid = 4, .executable = "System"},
                          .memory = process_memory{},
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
    const std::array script{failed, failed, attempt{.result = collected_snapshot{.rows = {}, .cause = denied}},
                            attempt{}, attempt{}};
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
    api.clock.wait = [&received, &reader, wait = api.clock.wait](const std::stop_token& token,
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

TEST(monitor_command, writes_a_warning_before_its_observation_and_flushes_each_one)
{
    const std::array script{attempt{}, attempt{.result = collected_snapshot{.rows = {}, .cause = denied}}, attempt{}};
    auto session = make_session(script);
    std::vector<std::string> writes;
    // The first word of each text is enough to tell what was written.
    const auto record = [&writes](std::string_view text) { writes.emplace_back(text.substr(0, text.find(' ', 0))); };
    const command_output output{.print = record,
                                .flush =
                                    [&writes] {
                                        writes.emplace_back("flush");
                                        return 0;
                                    },
                                .diagnose = record};
    EXPECT_EQ(run_command(monitor, session.cancellation, output, scripted_api(session)), 0);
    EXPECT_EQ(writes, vector_of<std::string>({"Observation", "flush", "warning:", "Observation", "flush", "Native",
                                              "Observation", "flush"}));
}

TEST(monitor_command, stops_when_a_warning_cannot_be_written)
{
    const std::array script{attempt{.result = collected_snapshot{.rows = {}, .cause = denied}}, attempt{}};
    auto session = make_session(script);
    command_result result;
    auto output = captured_output(result, {});
    output.diagnose = [&result](std::string_view text) {
        if (text.starts_with("warning:"))
        {
            throw pipe_error();
        }
        result.error += text;
    };
    EXPECT_NE(run_command(monitor, session.cancellation, output, scripted_api(session)), 0);
    EXPECT_TRUE(result.error.starts_with("monitoring stopped: pipe closed")) << result.error;
    EXPECT_EQ(result.output, "");
    EXPECT_EQ(session.capture_starts.size(), 1U);
}

static void expect_output_failure(output_failure failure, const std::string& prefix)
{
    const std::array script{attempt{}, attempt{}};
    auto session = make_session(script);
    const auto [status, error, output] = capture_command(monitor, session, failure);
    EXPECT_NE(status, 0);
    EXPECT_TRUE(error.starts_with(prefix)) << error;
    EXPECT_EQ(session.capture_starts.size(), 1U);
}

TEST(monitor_command, stops_with_an_error_when_output_fails)
{
    expect_output_failure(output_failure::print, "print failed: pipe closed");
    expect_output_failure(output_failure::flush, std::format("flush failed (errno {})\n", ENOSPC));
}

TEST(monitor_command, reports_an_unrecoverable_engine_error)
{
    command_result result;
    const auto status =
        run_command(monitor, std::stop_source{}, captured_output(result, {}), {.capture = [] -> collection_result {
                        throw std::system_error{std::make_error_code(std::errc::io_error), "capture"};
                    }});
    EXPECT_TRUE(result.error.starts_with("monitoring stopped: capture"));
    EXPECT_NE(status, 0);
}

static auto printed_usage(std::span<const std::int64_t> ticks) -> std::string
{
    collected_snapshot before;
    collected_snapshot after;
    for (const auto& [pid, busy] : std::views::zip(std::views::iota(1U), ticks))
    {
        process_row row{.info = {.pid = pid, .executable = ""}, .creation_time = 1, .user_time = 0, .kernel_time = 0};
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
        {0, 1, 9'999, 10'000, 14'999, 15'000, 25'000, 9'994'999, 9'995'000, 10'156'250, 10'156'251});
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
