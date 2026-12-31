#include "main_window.h"
#include "monitoring.h"
#include "system_theme.h"
#include <Windows.h>
#include <cstdlib>
#include <exception>

auto WINAPI wWinMain(HINSTANCE /*instance*/, HINSTANCE /*previous*/, LPWSTR /*arguments*/, int /*show_command*/) -> int
{
    bool has_started = false;
    try
    {
        main_window window{monitoring_api{}, {}, settings_reader{}};
        has_started = true;
        // Follows the shortcut or program that started this one, which can ask for a minimized window.
        window.run(SW_SHOWDEFAULT);
        return EXIT_SUCCESS;
    }
    catch (...)
    {
        const auto text = describe_failure(std::current_exception(), has_started);
        MessageBoxW(nullptr, text.c_str(), L"ProcessScope", MB_ICONERROR);
        return EXIT_FAILURE;
    }
}
