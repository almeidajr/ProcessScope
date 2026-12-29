#pragma once
#include "command.h"
#include "scripted_monitoring.h"
#include <gtest/gtest.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

enum class output_failure : std::uint8_t
{
    none,
    print,
    flush
};

struct command_result
{
    int status = 0;
    std::string error;
    std::string output;
};

inline auto pipe_error() -> std::system_error
{
    return {std::make_error_code(std::errc::broken_pipe), "pipe closed"};
}

// Keeps both streams in memory. The result must outlive the output.
inline auto captured_output(command_result& result, output_failure failure) -> command_output
{
    return {.print =
                [&result, failure](std::string_view text) {
                    if (failure == output_failure::print)
                    {
                        throw pipe_error();
                    }
                    result.output += text;
                },
            .flush =
                [failure] {
                    EXPECT_NE(failure, output_failure::print) << "flush after print failure";
                    if (failure == output_failure::flush)
                    {
                        errno = ENOSPC;
                        return EOF;
                    }
                    return 0;
                },
            .diagnose = [&result](std::string_view text) { result.error += text; }};
}

inline auto capture_command(std::span<const char* const> arguments, scripted_session& session, output_failure failure)
    -> command_result
{
    command_result result;
    result.status =
        run_command(arguments, session.cancellation, captured_output(result, failure), scripted_api(session));
    return result;
}
