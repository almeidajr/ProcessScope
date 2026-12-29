#pragma once
#include "command.h"
#include "scripted_monitoring.h"
#include <gtest/gtest.h>
#include <span>
#include <string>

struct command_result
{
    int status;
    std::string error;
    std::string output;
};

// Runs the command over the scripted session and captures both output streams.
inline auto capture_command(std::span<const char* const> arguments, scripted_session& session,
                            command_output destination) -> command_result
{
    testing::internal::CaptureStdout();
    testing::internal::CaptureStderr();
    const auto status = run_command(arguments, session.cancellation, destination, scripted_api(session));
    return {.status = status,
            .error = testing::internal::GetCapturedStderr(),
            .output = testing::internal::GetCapturedStdout()};
}
