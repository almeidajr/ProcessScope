#pragma once
#include "collection.h"
#include "monitoring.h"
#include "scripted_monitoring.h"
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <semaphore>
#include <stop_token>
#include <vector>

// Every wait in the tests of threads ends after this, so a deadlock fails instead of hanging.
inline constexpr std::chrono::seconds deadline{10};

inline auto is_signalled(std::counting_semaphore<>& signal) -> bool
{
    return signal.try_acquire_for(deadline);
}

// Runs the real engine one attempt at a time. A semaphore orders each access to the plain members.
struct stepped_engine
{
    std::vector<collection_result> results;
    std::size_t captures = 0;
    // Atomic, because a window can read it at any time.
    std::atomic<std::chrono::steady_clock::time_point> now = session_start;
    // Signalled after each delivery.
    std::counting_semaphore<> idle{0};
    std::counting_semaphore<> due{0};
};

// Throws std::out_of_range after the last result.
inline auto stepped_api(stepped_engine& engine) -> monitoring_api
{
    const auto wait = [&engine](const std::stop_token& stop, std::chrono::steady_clock::time_point time) {
        engine.idle.release(1);
        const std::stop_callback wake{stop, [&engine] { engine.due.release(1); }};
        EXPECT_TRUE(is_signalled(engine.due));
        engine.now = time;
    };
    return {.capture = [&engine] { return engine.results.at(engine.captures++); },
            .processor_count = [] { return 1U; },
            .clock = {.now = [&engine] -> std::chrono::steady_clock::time_point { return engine.now; },
                      .time_asleep = [] { return std::chrono::steady_clock::duration::zero(); },
                      .wait = wait}};
}

inline void step(stepped_engine& engine)
{
    engine.due.release(1);
    EXPECT_TRUE(is_signalled(engine.idle));
}
