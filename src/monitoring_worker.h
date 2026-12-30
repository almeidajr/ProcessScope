#pragma once
#include "monitoring.h"
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>

// Empty when the session that asked for the wake-up has ended.
struct monitoring_update
{
    // The latest one. It replaces those that were not taken in time.
    std::optional<monitoring_observation> observation = std::nullopt;
    // Whether any observation since the last update was degraded or failed, including the latest one.
    bool has_problem = false;
    // Why monitoring stopped by itself. The session hands over nothing more.
    std::optional<std::string> failure = std::nullopt;
};

enum class wake_attempt : std::uint8_t
{
    // The next observation tries again.
    repeatable,
    last
};

// Makes the window call take() soon, and returns whether that worked. It runs on the worker thread or inside start().
// It must not throw, and must not wait for the window, which can be waiting for the worker.
using wake_function = std::function<bool(wake_attempt)>;

// Runs one Monitoring Session at a time, away from the window's thread. Only the destructor waits for a capture.
class monitoring_worker
{
  public:
    monitoring_worker(wake_function wake_window, monitoring_api engine_api);

    // Replaces the running session. Errors arrive through take().
    void start(std::chrono::milliseconds interval) noexcept;

    // Nothing from the session is handed over after this returns.
    void end_session();

    [[nodiscard]] auto take() -> monitoring_update;

  private:
    void run_session(const std::stop_token& stop, std::chrono::milliseconds interval) noexcept;
    void hand_over(const std::stop_token& stop, monitoring_update update);

    wake_function wake;
    monitoring_api api;
    std::mutex guard;
    monitoring_update pending;
    bool is_wake_outstanding = false;
    // Declared last, so that its destructor joins the thread while the other members still exist.
    std::jthread session;
};
