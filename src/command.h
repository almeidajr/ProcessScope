#pragma once
#include <windows.h>

#include <cstdio>
#include <print>
#include <string_view>
#include <tlhelp32.h>

struct tool_help
{
    decltype(&CreateToolhelp32Snapshot) capture = CreateToolhelp32Snapshot;
    decltype(&Process32FirstW) first = Process32FirstW;
    decltype(&Process32NextW) next = Process32NextW;
};

struct command_output
{
    void (*print)(std::string_view) = [](std::string_view table) -> void { std::print("{}", table); };
    decltype(&std::fflush) flush = std::fflush;
};

auto run_command(tool_help api, command_output output) -> int;
auto run_command(tool_help api) -> int;
