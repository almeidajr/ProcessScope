#include "clock.h"
// NOLINTNEXTLINE(misc-include-cleaner): realtimeapiset.h does not compile without it.
#include <Windows.h>

#include <chrono>
#include <cstdint>
#include <ratio>
#include <realtimeapiset.h>
#include <semaphore>
#include <stop_token>
#include <tuple>

static auto awake_ticks() -> ULONGLONG
{
    ULONGLONG ticks = 0;
    // Fails only for a null pointer.
    QueryUnbiasedInterruptTime(&ticks);
    return ticks;
}

auto time_asleep() -> std::chrono::steady_clock::duration
{
    using interrupt_ticks = std::chrono::duration<std::int64_t, std::ratio_multiply<std::hecto, std::nano>>;
    while (true)
    {
        const auto awake = awake_ticks();
        ULONGLONG total = 0;
        QueryInterruptTime(&total);
        // Both clocks advance on the same timer tick. Retry when one falls between the reads, so that a delay is not
        // mistaken for sleep.
        if (awake_ticks() == awake)
        {
            return interrupt_ticks{static_cast<std::int64_t>(total - awake)};
        }
    }
}

void wait_until(const std::stop_token& cancellation, std::chrono::steady_clock::time_point time)
{
    std::binary_semaphore cancelled{0};
    const std::stop_callback wake{cancellation, [&cancelled] { cancelled.release(1); }};
    std::ignore = cancelled.try_acquire_until(time);
}
