#pragma once
#include <stop_token>
#include <wil/resource.h>

void restore_ctrl_c() noexcept;
using unique_ctrl_c_handler = wil::unique_call<decltype(&restore_ctrl_c), &restore_ctrl_c>;

// Turns Ctrl+C into a stop request until the result is destroyed. The source must outlive the result.
// Throws if Windows rejects the handler. Only one handler can be active.
[[nodiscard]] auto cancel_on_ctrl_c(std::stop_source& source) -> unique_ctrl_c_handler;
