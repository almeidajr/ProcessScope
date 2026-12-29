#pragma once
#include "collection.h"
#include "monitoring.h"
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <optional>
#include <span>
#include <stop_token>
#include <utility>
#include <vector>

struct attempt
{
    collection_result result = measured_snapshot{};
    std::chrono::steady_clock::duration capture{};
    std::chrono::steady_clock::duration delivery{};
    std::uint32_t processors = 1;
};

inline constexpr std::chrono::steady_clock::time_point session_start{std::chrono::hours{5}};
inline constexpr auto session_wall_start =
    std::chrono::sys_days{std::chrono::year{2026} / 12 / 29} + std::chrono::hours{14} + std::chrono::milliseconds{7};

// Starts once the simulated clock reaches the given time.
struct scripted_sleep
{
    std::chrono::steady_clock::duration start;
    std::chrono::steady_clock::duration length;
};

// A simulated clock that the scripted attempts advance.
struct scripted_session
{
    std::vector<attempt> script;
    std::stop_source cancellation;
    std::chrono::steady_clock::time_point now = session_start;
    std::optional<scripted_sleep> sleep;
    std::chrono::steady_clock::duration asleep{};
    std::vector<std::chrono::milliseconds> capture_starts;
    std::vector<monitoring_observation> observations;
};

inline auto make_session(std::span<const attempt> script) -> scripted_session
{
    scripted_session session;
    session.script.assign(script.begin(), script.end());
    return session;
}

// Spends working time, which a sleep interrupts without shortening it.
inline void advance(scripted_session& session, std::chrono::steady_clock::duration time)
{
    session.now += time;
    if (session.sleep && session.now >= session_start + session.sleep->start)
    {
        session.now += session.sleep->length;
        session.asleep += session.sleep->length;
        session.sleep.reset();
    }
}

// Serves each scripted attempt once and cancels during the wait after the last one. The session must outlive the API.
inline auto scripted_api(scripted_session& session) -> monitoring_api
{
    return {.capture =
                [&session] {
                    const auto& current = session.script.at(session.capture_starts.size());
                    session.capture_starts.push_back(
                        std::chrono::duration_cast<std::chrono::milliseconds>(session.now - session_start));
                    advance(session, current.capture);
                    return current.result;
                },
            .now = [&session] { return session.now; },
            .wall_clock =
                [&session] {
                    return session_wall_start +
                           std::chrono::floor<std::chrono::milliseconds>(session.now - session_start);
                },
            .processor_count = [&session] { return session.script.at(session.capture_starts.size() - 1).processors; },
            .wait =
                [&session](const std::stop_token& /*cancellation*/, std::chrono::steady_clock::time_point start) {
                    advance(session, std::max(start - session.now, std::chrono::steady_clock::duration::zero()));
                    if (session.capture_starts.size() == session.script.size())
                    {
                        session.cancellation.request_stop();
                    }
                },
            .time_asleep = [&session] { return session.asleep; }};
}

// Runs the real engine over the script and records what it delivers.
inline auto run_script(std::span<const attempt> script, std::chrono::milliseconds interval,
                       const std::optional<scripted_sleep>& sleep) -> scripted_session
{
    auto session = make_session(script);
    session.sleep = sleep;
    const auto record = [&session](monitoring_observation observation) {
        advance(session, session.script.at(session.observations.size()).delivery);
        session.observations.push_back(std::move(observation));
    };
    run_monitoring({.interval = interval, .cancellation = session.cancellation.get_token(), .consumer = record},
                   scripted_api(session));
    return session;
}

inline auto run_script(std::span<const attempt> script, std::chrono::milliseconds interval) -> scripted_session
{
    return run_script(script, interval, std::nullopt);
}

inline auto starts(std::initializer_list<std::chrono::milliseconds> times) -> std::vector<std::chrono::milliseconds>
{
    std::vector<std::chrono::milliseconds> result;
    result.assign(times);
    return result;
}
