#include "monitoring_worker.h"
#include "monitoring.h"
#include <chrono>
#include <exception>
#include <future>
#include <mutex>
#include <stop_token>
#include <thread>
#include <tuple>
#include <utility>

monitoring_worker::monitoring_worker(wake_function wake_window, monitoring_api engine_api)
    : wake{std::move(wake_window)}, api{std::move(engine_api)}
{
}

void monitoring_worker::start(std::chrono::milliseconds interval) noexcept
try
{
    end_session();
    // The new thread receives the previous one only once it exists. If it cannot start, nothing has to wait here.
    std::promise<std::jthread> previous;
    std::jthread next{[this, interval, ended = previous.get_future()](const std::stop_token& stop) mutable {
        // Destroying the previous thread waits for it.
        std::ignore = ended.get();
        run_session(stop, interval);
    }};
    previous.set_value(std::exchange(session, std::move(next)));
}
catch (const std::exception& error)
{
    // shortcut: this goes unannounced if the previous session's wake-up is still being sent and fails. Wake again after
    // such a failure if that ever happens.
    hand_over({}, {.failure = error.what()});
}

void monitoring_worker::end_session()
{
    // The order matters: a delivery either sees the stop request or happens before the discard.
    session.request_stop();
    // Destroyed after the lock is released.
    monitoring_update discarded;
    const std::scoped_lock lock{guard};
    // A wake-up that is still outstanding stays so.
    std::swap(discarded, pending);
}

auto monitoring_worker::take() -> monitoring_update
{
    const std::scoped_lock lock{guard};
    is_wake_outstanding = false;
    return std::exchange(pending, {});
}

void monitoring_worker::run_session(const std::stop_token& stop, std::chrono::milliseconds interval) noexcept
try
{
    const auto consumer = [this, &stop](monitoring_observation observation) {
        const bool has_problem = !observation.outcome || observation.outcome->cause;
        hand_over(stop, {.observation = std::move(observation), .has_problem = has_problem});
    };
    run_monitoring({.interval = interval, .cancellation = stop, .consumer = consumer}, api);
}
catch (const std::exception& error)
{
    hand_over(stop, {.failure = error.what()});
}
catch (...)
{
    hand_over(stop, {.failure = "unknown error"});
}

void monitoring_worker::hand_over(const std::stop_token& stop, monitoring_update update)
{
    const auto attempt = update.failure ? wake_attempt::last : wake_attempt::repeatable;
    {
        const std::scoped_lock lock{guard};
        if (stop.stop_requested())
        {
            return;
        }
        if (update.observation)
        {
            // The replaced observation is destroyed after the lock is released.
            pending.observation.swap(update.observation);
        }
        pending.has_problem = pending.has_problem || update.has_problem;
        pending.failure = std::move(update.failure);
        if (std::exchange(is_wake_outstanding, true))
        {
            return;
        }
    }
    if (!wake(attempt))
    {
        const std::scoped_lock lock{guard};
        is_wake_outstanding = false;
    }
}
