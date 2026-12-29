#pragma once
#include <chrono>

// The total time that the computer has slept or hibernated since Windows started. It changes only when a sleep ends.
[[nodiscard]] auto time_asleep() -> std::chrono::steady_clock::duration;
