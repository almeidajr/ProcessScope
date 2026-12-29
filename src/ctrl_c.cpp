#include "ctrl_c.h"
#include <consoleapi.h>
#include <mutex>
#include <stop_token>
#include <system_error>

// Windows calls the handler on its own thread and passes no context, so it has to find the source through shared state.
// The mutex keeps the source alive while a handler uses it.
namespace
{
struct handler_state
{
    std::mutex guard;
    std::stop_source* active = nullptr;
};
} // namespace

static auto shared_state() -> handler_state&
{
    static handler_state state;
    return state;
}

static auto WINAPI request_stop(DWORD event) -> BOOL
{
    if (event != CTRL_C_EVENT)
    {
        return FALSE;
    }
    auto& state = shared_state();
    const std::scoped_lock lock{state.guard};
    if (state.active != nullptr)
    {
        state.active->request_stop();
    }
    return TRUE;
}

static void set_active(std::stop_source* source)
{
    auto& state = shared_state();
    const std::scoped_lock lock{state.guard};
    state.active = source;
}

void restore_ctrl_c() noexcept
{
    SetConsoleCtrlHandler(&request_stop, FALSE);
    set_active(nullptr);
}

auto cancel_on_ctrl_c(std::stop_source& source) -> unique_ctrl_c_handler
{
    set_active(&source);
    unique_ctrl_c_handler handler;
    if (SetConsoleCtrlHandler(&request_stop, TRUE) == FALSE)
    {
        throw std::system_error{static_cast<int>(GetLastError()), std::system_category(), "SetConsoleCtrlHandler"};
    }
    return handler;
}
