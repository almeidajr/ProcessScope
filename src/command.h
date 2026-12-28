#pragma once
#include <windows.h>

#include <tlhelp32.h>

struct tool_help
{
    decltype(&CreateToolhelp32Snapshot) capture = CreateToolhelp32Snapshot;
    decltype(&Process32FirstW) first = Process32FirstW;
    decltype(&Process32NextW) next = Process32NextW;
};

auto run_command(tool_help api) -> int;
