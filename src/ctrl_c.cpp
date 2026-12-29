#include "ctrl_c.h"
#include <consoleapi.h>
#include <mutex>
#include <stop_token>
#include <wil/result_macros.h>

// Windows calls the handler on its own thread and passes no context, so it has to find the source through globals.
// The mutex keeps the source alive while a handler uses it.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
static std::mutex guard;
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
static std::stop_source* active = nullptr;

static auto WINAPI request_stop(DWORD event) -> BOOL
{
    if (event != CTRL_C_EVENT)
    {
        return FALSE;
    }
    const std::scoped_lock lock{guard};
    if (active != nullptr)
    {
        active->request_stop();
    }
    return TRUE;
}

static void set_active(std::stop_source* source)
{
    const std::scoped_lock lock{guard};
    active = source;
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
    THROW_IF_WIN32_BOOL_FALSE(SetConsoleCtrlHandler(&request_stop, TRUE));
    return handler;
}
