#include "captured_command.h"
#include "scripted_monitoring.h"
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <format>
#include <span>
#include <string_view>
#include <vector>

using namespace std::chrono_literals;

static constexpr std::string_view usage =
    "Usage: ProcessScope.exe [--monitor [--interval <milliseconds>] | --help]\n"
    "\n"
    "Without options, ProcessScope prints one Process Snapshot.\n"
    "\n"
    "Options:\n"
    "  --monitor                  Print a Monitoring Observation at each interval until Ctrl+C.\n"
    "  --interval <milliseconds>  Set the monitoring interval, at least 100. The default is 1000.\n"
    "  --help                     Print this help.\n";

static constexpr std::array help{"--help"};

TEST(arguments, prints_help_without_capturing)
{
    scripted_session session;
    const auto [status, error, output] = capture_command(help, session, {});
    EXPECT_EQ(status, 0);
    EXPECT_EQ(error, "");
    EXPECT_EQ(output, usage);
    EXPECT_TRUE(session.capture_starts.empty());
}

TEST(arguments, fails_when_help_cannot_be_flushed)
{
    scripted_session session;
    const auto flush = [](std::FILE* /*stream*/) { return EOF; };
    const auto [status, error, output] = capture_command(help, session, {.flush = flush});
    EXPECT_NE(status, 0);
    EXPECT_TRUE(error.starts_with("flush failed (errno ")) << error;
}

static auto monitored_starts(std::span<const char* const> arguments) -> std::vector<std::chrono::milliseconds>
{
    const std::array script{attempt{}, attempt{}};
    auto session = make_session(script);
    const auto [status, error, output] = capture_command(arguments, session, {});
    EXPECT_EQ(status, 0);
    EXPECT_EQ(error, "");
    return session.capture_starts;
}

TEST(arguments, monitors_at_the_chosen_interval_or_every_second)
{
    EXPECT_EQ(monitored_starts(std::array{"--monitor"}), vector_of({0ms, 1000ms}));
    EXPECT_EQ(monitored_starts(std::array{"--monitor", "--interval", "500"}), vector_of({0ms, 500ms}));
    EXPECT_EQ(monitored_starts(std::array{"--monitor", "--interval", "100"}), vector_of({0ms, 100ms}));
    EXPECT_EQ(monitored_starts(std::array{"--interval", "60000", "--monitor"}), vector_of({0ms, 60000ms}));
}

static void expect_rejected(std::span<const char* const> arguments, std::string_view problem)
{
    scripted_session session;
    const auto [status, error, output] = capture_command(arguments, session, {});
    EXPECT_NE(status, 0);
    EXPECT_EQ(error, std::format("{}\n{}", problem, usage));
    EXPECT_EQ(output, "");
    EXPECT_TRUE(session.capture_starts.empty());
}

TEST(arguments, rejects_unknown_arguments)
{
    expect_rejected(std::array{""}, R"(Unknown argument "".)");
    expect_rejected(std::array{"--Monitor"}, R"(Unknown argument "--Monitor".)");
    expect_rejected(std::array{"--monitor", "500"}, R"(Unknown argument "500".)");
    expect_rejected(std::array{"--monitor", "--interval=500"}, R"(Unknown argument "--interval=500".)");
    expect_rejected(std::array{"\x{1b}[2J"}, R"(Unknown argument "\u{1b}[2J".)");
}

TEST(arguments, rejects_duplicate_options)
{
    expect_rejected(std::array{"--monitor", "--monitor"}, "--monitor is given more than once.");
    expect_rejected(std::array{"--monitor", "--interval", "500", "--interval", "500"},
                    "--interval is given more than once.");
}

TEST(arguments, rejects_an_interval_without_a_value_or_monitoring)
{
    expect_rejected(std::array{"--monitor", "--interval"}, "--interval requires a value.");
    expect_rejected(std::array{"--interval", "500"}, "--interval requires --monitor.");
}

TEST(arguments, rejects_intervals_that_are_not_whole_numbers)
{
    for (const auto* value : {"", "+500", "-500", " 500", "500 ", "500ms", "500.5", "1e3", "0x100", "--monitor"})
    {
        expect_rejected(std::array{"--monitor", "--interval", value},
                        std::format(R"(--interval "{}" is not a whole number of milliseconds.)", value));
    }
}

TEST(arguments, rejects_intervals_outside_the_supported_range)
{
    for (const auto* value : {"0", "99"})
    {
        expect_rejected(std::array{"--monitor", "--interval", value},
                        std::format("--interval {} is below the minimum of 100 milliseconds.", value));
    }
    for (const auto* value : {"9223372036854775808", "100000000000000000000000000000"})
    {
        expect_rejected(std::array{"--monitor", "--interval", value},
                        std::format("--interval {} is too large.", value));
    }
}

TEST(arguments, rejects_help_combined_with_anything_else)
{
    expect_rejected(std::array{"--help", "--monitor"}, "--help must be the only argument.");
    expect_rejected(std::array{"--monitor", "--interval", "500", "--help"}, "--help must be the only argument.");
    expect_rejected(std::array{"--help", "--help"}, "--help must be the only argument.");
}
