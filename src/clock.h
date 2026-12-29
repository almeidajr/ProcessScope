#pragma once
#include <chrono>
#include <functional>
#include <stop_token>

auto time_asleep() -> std::chrono::steady_clock::duration;

void wait_until(const std::stop_token& cancellation, std::chrono::steady_clock::time_point time);

// The readings and waits must describe the same time.
struct monitoring_clock
{
    std::function<std::chrono::steady_clock::time_point()> now = &std::chrono::steady_clock::now;
    std::function<std::chrono::system_clock::time_point()> wall_time = &std::chrono::system_clock::now;
    // A changed value means that the computer has resumed from sleep.
    std::function<std::chrono::steady_clock::duration()> time_asleep = &::time_asleep;
    std::function<void(const std::stop_token&, std::chrono::steady_clock::time_point)> wait = &wait_until;
};
