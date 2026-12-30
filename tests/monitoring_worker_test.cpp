#include "collection.h"
#include "monitoring.h"
#include "monitoring_worker.h"
#include "scripted_monitoring.h"
#include <gtest/gtest.h>
#include <wil/resource.h>
#include <wil/result_macros.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <functional>
#include <future>
#include <jobapi2.h>
#include <optional>
#include <processthreadsapi.h>
#include <semaphore>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

static constexpr auto second = 1000ms;
static constexpr auto too_short = 99ms;
// Every wait in these tests ends after this, so a deadlock fails instead of hanging.
static constexpr auto deadline = 10s;

static auto is_signalled(std::counting_semaphore<>& signal) -> bool
{
    return signal.try_acquire_for(deadline);
}

namespace
{
// Runs the real engine one attempt at a time. A semaphore orders each access to the plain members.
struct stepped_engine
{
    std::vector<collection_result> results;
    std::size_t captures = 0;
    std::chrono::steady_clock::time_point now = session_start;
    // Signalled after each delivery.
    std::counting_semaphore<> idle{0};
    std::counting_semaphore<> due{0};
};

struct fake_window
{
    std::atomic<bool> can_wake = true;
    std::vector<wake_attempt> attempts;
    std::counting_semaphore<> woken{0};
};
} // namespace

// Throws std::out_of_range after the last result.
static auto stepped_api(stepped_engine& engine) -> monitoring_api
{
    const auto wait = [&engine](const std::stop_token& stop, std::chrono::steady_clock::time_point time) {
        engine.idle.release(1);
        const std::stop_callback wake{stop, [&engine] { engine.due.release(1); }};
        EXPECT_TRUE(is_signalled(engine.due));
        engine.now = time;
    };
    return {.capture = [&engine] { return engine.results.at(engine.captures++); },
            .processor_count = [] { return 1U; },
            .clock = {.now = [&engine] { return engine.now; }, .time_asleep = [] { return 0s; }, .wait = wait}};
}

static auto wake_function_of(fake_window& window) -> wake_function
{
    return [&window](wake_attempt attempt) {
        window.attempts.push_back(attempt);
        const bool was_woken = window.can_wake;
        window.woken.release(1);
        return was_woken;
    };
}

static void step(stepped_engine& engine)
{
    engine.due.release(1);
    EXPECT_TRUE(is_signalled(engine.idle));
}

static auto number_in(const monitoring_update& update) -> std::optional<std::uint64_t>
{
    return update.observation.transform([](const auto& observation) { return observation.number; });
}

static auto taken_number(monitoring_worker& worker) -> std::optional<std::uint64_t>
{
    return number_in(worker.take());
}

static auto taken_pid(monitoring_worker& worker) -> std::optional<std::uint32_t>
{
    return worker.take().observation.transform(
        [](const auto& observation) { return observation.outcome.value().processes.at(0).row.info.pid; });
}

TEST(monitoring_worker, hands_over_an_observation_and_wakes_the_window)
{
    stepped_engine engine{.results = vector_of<collection_result>({collected_snapshot{}})};
    fake_window window;
    monitoring_worker worker{wake_function_of(window), stepped_api(engine)};
    worker.start(second);
    ASSERT_TRUE(is_signalled(engine.idle));
    EXPECT_EQ(window.attempts, vector_of({wake_attempt::repeatable}));
    EXPECT_EQ(taken_number(worker), 1U);
    EXPECT_EQ(taken_number(worker), std::nullopt);
}

TEST(monitoring_worker, keeps_the_latest_observation_and_wakes_once_until_it_is_taken)
{
    stepped_engine engine{
        .results = vector_of<collection_result>({collected_snapshot{}, collected_snapshot{}, collected_snapshot{}})};
    fake_window window;
    monitoring_worker worker{wake_function_of(window), stepped_api(engine)};
    worker.start(second);
    ASSERT_TRUE(is_signalled(engine.idle));
    step(engine);
    EXPECT_EQ(window.attempts.size(), 1U);
    EXPECT_EQ(taken_number(worker), 2U);
    step(engine);
    EXPECT_EQ(window.attempts.size(), 2U);
    EXPECT_EQ(taken_number(worker), 3U);
}

TEST(monitoring_worker, reports_a_problem_that_a_later_observation_replaced)
{
    const collection_result failed = std::unexpected(collection_failure{.native = denied, .fallback = no_snapshot});
    stepped_engine engine{.results = vector_of<collection_result>(
                              {failed, collected_snapshot{}, collected_snapshot{}, degraded(denied)})};
    fake_window window;
    monitoring_worker worker{wake_function_of(window), stepped_api(engine)};
    worker.start(second);
    ASSERT_TRUE(is_signalled(engine.idle));
    step(engine);
    const auto recovered = worker.take();
    EXPECT_TRUE(recovered.has_problem);
    EXPECT_EQ(number_in(recovered), 2U);
    step(engine);
    EXPECT_FALSE(worker.take().has_problem);
    step(engine);
    EXPECT_TRUE(worker.take().has_problem);
}

TEST(monitoring_worker, tries_to_wake_the_window_again_with_the_next_observation)
{
    stepped_engine engine{
        .results = vector_of<collection_result>({collected_snapshot{}, collected_snapshot{}, collected_snapshot{}})};
    fake_window window;
    window.can_wake = false;
    monitoring_worker worker{wake_function_of(window), stepped_api(engine)};
    worker.start(second);
    ASSERT_TRUE(is_signalled(engine.idle));
    window.can_wake = true;
    step(engine);
    step(engine);
    EXPECT_EQ(window.attempts, vector_of({wake_attempt::repeatable, wake_attempt::repeatable}));
    EXPECT_EQ(taken_number(worker), 3U);
}

TEST(monitoring_worker, hands_over_an_engine_error_with_the_last_wake_up_of_the_session)
{
    stepped_engine engine;
    fake_window window;
    monitoring_worker worker{wake_function_of(window), stepped_api(engine)};
    worker.start(too_short);
    ASSERT_TRUE(is_signalled(window.woken));
    EXPECT_EQ(window.attempts, vector_of({wake_attempt::last}));
    const auto update = worker.take();
    EXPECT_EQ(update.failure, "monitoring interval is below the minimum");
    EXPECT_FALSE(update.observation);
}

TEST(monitoring_worker, keeps_an_observation_that_an_engine_error_follows)
{
    stepped_engine engine{.results = vector_of<collection_result>({degraded(denied)})};
    fake_window window;
    window.can_wake = false;
    monitoring_worker worker{wake_function_of(window), stepped_api(engine)};
    worker.start(second);
    ASSERT_TRUE(is_signalled(window.woken));
    ASSERT_TRUE(is_signalled(engine.idle));
    engine.due.release(1);
    ASSERT_TRUE(is_signalled(window.woken));
    EXPECT_EQ(window.attempts, vector_of({wake_attempt::repeatable, wake_attempt::last}));
    const auto update = worker.take();
    EXPECT_TRUE(update.failure);
    EXPECT_TRUE(update.has_problem);
    EXPECT_EQ(number_in(update), 1U);
}

TEST(monitoring_worker, hands_over_an_error_of_an_unknown_type)
{
    stepped_engine engine;
    auto api = stepped_api(engine);
    api.capture = [] -> collection_result { std::rethrow_exception(std::make_exception_ptr(1)); };
    fake_window window;
    monitoring_worker worker{wake_function_of(window), api};
    worker.start(second);
    ASSERT_TRUE(is_signalled(window.woken));
    EXPECT_EQ(worker.take().failure, "unknown error");
}

TEST(monitoring_worker, monitors_again_after_an_engine_error)
{
    stepped_engine engine{.results = vector_of<collection_result>({collected_snapshot{}})};
    fake_window window;
    monitoring_worker worker{wake_function_of(window), stepped_api(engine)};
    worker.start(too_short);
    ASSERT_TRUE(is_signalled(window.woken));
    // The wake-up for the error is still outstanding, and it delivers the new session's observation instead.
    worker.start(second);
    ASSERT_TRUE(is_signalled(engine.idle));
    EXPECT_EQ(window.attempts.size(), 1U);
    const auto update = worker.take();
    EXPECT_FALSE(update.failure);
    EXPECT_EQ(number_in(update), 1U);
}

TEST(monitoring_worker, discards_what_an_ended_session_left_behind)
{
    stepped_engine engine{.results = vector_of<collection_result>({degraded(denied), collected_snapshot{}})};
    fake_window window;
    monitoring_worker worker{wake_function_of(window), stepped_api(engine)};
    worker.start(second);
    ASSERT_TRUE(is_signalled(engine.idle));
    worker.end_session();
    const auto ended = worker.take();
    EXPECT_FALSE(ended.observation);
    EXPECT_FALSE(ended.has_problem);
    worker.start(second);
    ASSERT_TRUE(is_signalled(engine.idle));
    EXPECT_EQ(taken_number(worker), 1U);
}

TEST(monitoring_worker, drops_an_observation_when_the_session_ends_just_before_its_delivery)
{
    stepped_engine engine{.results = vector_of<collection_result>({collected_snapshot{}})};
    fake_window window;
    std::optional<monitoring_worker> worker;
    std::counting_semaphore<> ended{0};
    auto api = stepped_api(engine);
    // The engine reads this once more after its last check for a stop.
    api.clock.time_asleep = [&worker, &ended, calls = 0]() mutable -> std::chrono::steady_clock::duration {
        if (constexpr int calls_before_delivery = 3; ++calls == calls_before_delivery)
        {
            worker->end_session();
            ended.release(1);
        }
        return 0s;
    };
    worker.emplace(wake_function_of(window), api);
    worker->start(second);
    ASSERT_TRUE(is_signalled(ended));
    worker.reset();
    EXPECT_TRUE(window.attempts.empty());
}

namespace
{
// A capture that lasts until the test releases it. The PID tells which capture a snapshot comes from.
struct held_capture
{
    std::atomic<int> running = 0;
    std::atomic<std::uint32_t> finished = 0;
    std::counting_semaphore<> started{0};
    std::counting_semaphore<> release{0};
};
} // namespace

static auto capture_and_hold(held_capture& held) -> collection_result
{
    EXPECT_EQ(++held.running, 1);
    held.started.release(1);
    EXPECT_TRUE(is_signalled(held.release));
    --held.running;
    collected_snapshot snapshot;
    snapshot.rows.push_back({.info = {.pid = ++held.finished, .executable = "process"}});
    return snapshot;
}

TEST(monitoring_worker, starts_a_session_at_once_while_a_capture_of_the_previous_one_runs)
{
    stepped_engine engine;
    held_capture held;
    auto api = stepped_api(engine);
    api.capture = [&held] { return capture_and_hold(held); };
    fake_window window;
    monitoring_worker worker{wake_function_of(window), api};
    worker.start(second);
    ASSERT_TRUE(is_signalled(held.started));
    worker.start(second);
    worker.start(second);
    EXPECT_EQ(held.finished, 0U);
    held.release.release(2);
    ASSERT_TRUE(is_signalled(engine.idle));
    // The second session ended before it could capture, and nothing from the first one arrives.
    EXPECT_EQ(window.attempts.size(), 1U);
    EXPECT_EQ(taken_pid(worker), 2U);
}

namespace
{

struct destruction
{
    std::jthread thread;
    std::future<void> done;
};

} // namespace

// Destroys the worker on another thread, so that the test can act while the destructor waits.
static auto destroy(std::optional<monitoring_worker>& worker) -> destruction
{
    std::packaged_task<void()> task{[&worker] { worker.reset(); }};
    auto done = task.get_future();
    return {.thread = std::jthread{std::move(task)}, .done = std::move(done)};
}

TEST(monitoring_worker, stops_while_idle)
{
    stepped_engine engine{.results = vector_of<collection_result>({collected_snapshot{}})};
    fake_window window;
    std::optional<monitoring_worker> worker{std::in_place, wake_function_of(window), stepped_api(engine)};
    worker->start(second);
    ASSERT_TRUE(is_signalled(engine.idle));
    EXPECT_EQ(destroy(worker).done.wait_for(deadline), std::future_status::ready);
}

TEST(monitoring_worker, stops_only_after_a_held_capture_returns)
{
    stepped_engine engine;
    held_capture held;
    auto api = stepped_api(engine);
    api.capture = [&held] { return capture_and_hold(held); };
    fake_window window;
    std::optional<monitoring_worker> worker{std::in_place, wake_function_of(window), api};
    worker->start(second);
    ASSERT_TRUE(is_signalled(held.started));
    const auto stopped = destroy(worker);
    EXPECT_EQ(stopped.done.wait_for(20ms), std::future_status::timeout);
    held.release.release(1);
    EXPECT_EQ(stopped.done.wait_for(deadline), std::future_status::ready);
    EXPECT_EQ(held.finished, 1U);
    EXPECT_TRUE(window.attempts.empty());
}

TEST(monitoring_worker, stops_during_a_delivery)
{
    stepped_engine engine{.results = vector_of<collection_result>({collected_snapshot{}})};
    std::counting_semaphore<> delivering{0};
    std::counting_semaphore<> delivered{0};
    const auto wake = [&delivering, &delivered](wake_attempt /*attempt*/) {
        delivering.release(1);
        return is_signalled(delivered);
    };
    std::optional<monitoring_worker> worker{std::in_place, wake, stepped_api(engine)};
    worker->start(second);
    ASSERT_TRUE(is_signalled(delivering));
    // The window can end the session and take the pending update meanwhile, because the worker holds no lock.
    worker->end_session();
    EXPECT_EQ(taken_number(*worker), std::nullopt);
    const auto stopped = destroy(worker);
    delivered.release(1);
    EXPECT_EQ(stopped.done.wait_for(deadline), std::future_status::ready);
}

namespace
{
// Tags each snapshot with the session that was current when its capture started, as a PID.
struct restarted_engine
{
    std::atomic<std::uint32_t> session = 0;
    std::atomic<int> running = 0;
    // Not atomic, because sessions must never run at the same time.
    std::chrono::steady_clock::time_point now = session_start;
};
} // namespace

static auto capture_for_a_moment(restarted_engine& engine) -> collection_result
{
    EXPECT_EQ(++engine.running, 1);
    collected_snapshot snapshot;
    snapshot.rows.push_back({.info = {.pid = engine.session, .executable = "process"}});
    // Sleeping would take much longer than this.
    const auto end = std::chrono::steady_clock::now() + 200us;
    while (std::chrono::steady_clock::now() < end)
    {
        std::this_thread::yield();
    }
    --engine.running;
    return snapshot;
}

// Waits only for wake-ups, like the window, so a lost one fails.
static auto next_session(monitoring_worker& worker, std::counting_semaphore<>& woken) -> std::optional<std::uint32_t>
{
    while (is_signalled(woken))
    {
        if (const auto session = taken_pid(worker); session.has_value())
        {
            return session;
        }
    }
    return std::nullopt;
}

TEST(monitoring_worker, restarts_1000_times_without_overlapping_captures_or_data_from_an_ended_session)
{
    constexpr std::uint32_t restarts = 1000;
    restarted_engine engine;
    const auto wait = [&engine](const std::stop_token& /*stop*/, std::chrono::steady_clock::time_point time) {
        engine.now = time;
    };
    const monitoring_api api{
        .capture = [&engine] { return capture_for_a_moment(engine); },
        .processor_count = [] { return 1U; },
        .clock = {.now = [&engine] { return engine.now; }, .time_asleep = [] { return 0s; }, .wait = wait}};
    std::counting_semaphore<> woken{0};
    const auto wake = [&woken](wake_attempt /*attempt*/) {
        woken.release(1);
        return true;
    };
    monitoring_worker worker{wake, api};
    for (std::uint32_t session = 1; session <= restarts; ++session)
    {
        engine.session = session;
        worker.start(second);
        // Every other session ends before or during its first capture.
        if (session % 2 == 0)
        {
            ASSERT_EQ(next_session(worker, woken), session);
        }
        else
        {
            ASSERT_EQ(taken_pid(worker).value_or(session), session);
        }
    }
}

// Handling an exception needs memory, which must already be committed when the limit applies.
static void commit_memory()
{
    constexpr std::size_t size = 128UZ * 1024;
    std::array<volatile std::byte, size> stack{};
    for (auto& byte : stack)
    {
        byte = std::byte{1};
    }
    std::vector<std::byte> heap;
    heap.resize(size);
}

// Limits this process to the memory it already uses, so that Windows cannot create another thread. Undone by zero.
static void limit_memory(HANDLE job, std::size_t bytes)
{
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = bytes == 0 ? 0 : JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.ProcessMemoryLimit = bytes;
    THROW_IF_WIN32_BOOL_FALSE(SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)));
}

TEST(monitoring_worker, hands_over_the_error_of_a_thread_that_cannot_start_without_waiting_for_a_capture)
{
    stepped_engine engine;
    held_capture held;
    auto api = stepped_api(engine);
    api.capture = [&held] { return capture_and_hold(held); };
    fake_window window;
    monitoring_worker worker{wake_function_of(window), api};
    const wil::unique_handle job{CreateJobObjectW(nullptr, nullptr)};
    THROW_IF_WIN32_BOOL_FALSE(AssignProcessToJobObject(job.get(), GetCurrentProcess()));
    worker.start(second);
    ASSERT_TRUE(is_signalled(held.started));
    commit_memory();
    constexpr std::size_t page = 4096;
    limit_memory(job.get(), page);
    worker.start(second);
    limit_memory(job.get(), 0);
    EXPECT_EQ(held.finished, 0U);
    EXPECT_EQ(window.attempts, vector_of({wake_attempt::last}));
    const auto failure = worker.take().failure.value_or("");
    EXPECT_TRUE(failure.starts_with("resource unavailable try again")) << failure;
    worker.start(second);
    held.release.release(2);
    ASSERT_TRUE(is_signalled(engine.idle));
    EXPECT_EQ(taken_pid(worker), 2U);
}
