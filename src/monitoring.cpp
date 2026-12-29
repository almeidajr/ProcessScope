#include "monitoring.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <utility>

void wait_for_start(const std::stop_token& cancellation, std::chrono::steady_clock::time_point start)
{
    std::mutex mutex;
    std::condition_variable_any wake;
    std::unique_lock lock{mutex};
    wake.wait_until(lock, cancellation, start, [] -> bool { return false; });
}

void run_monitoring(std::chrono::milliseconds interval, const std::stop_token& cancellation,
                    const std::function<void(monitoring_observation)>& consumer, const monitoring_api& api)
{
    if (interval < minimum_monitoring_interval)
    {
        throw std::invalid_argument{"monitoring interval is below the minimum"};
    }
    // Half the clock's range, about 146 years, keeps the schedule from overflowing.
    constexpr auto longest =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::duration::max()) / 2;
    interval = std::min(interval, longest);
    auto start = api.now();
    std::optional<std::chrono::steady_clock::time_point> previous;
    for (std::uint64_t number = 1; !cancellation.stop_requested(); ++number)
    {
        auto result = api.capture();
        const auto completed = api.now();
        const auto completed_at = api.wall_clock();
        if (cancellation.stop_requested())
        {
            return;
        }
        consumer({.number = number,
                  .completed_at = completed_at,
                  .since_previous = previous.transform([completed](auto time) -> auto { return completed - time; }),
                  .result = std::move(result)});
        previous = completed;
        start += interval;
        // Skip missed starts, but keep one that is due exactly now.
        if (const auto overrun = api.now() - start; overrun > std::chrono::steady_clock::duration::zero())
        {
            start += interval * (((overrun - std::chrono::steady_clock::duration{1}) / interval) + 1);
        }
        api.wait(cancellation, start);
    }
}
