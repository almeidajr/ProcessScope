#pragma once
#include <Windows.h>

#include <TlHelp32.h>
#include <cstdio>
#include <print>
#include <string_view>

struct tool_help
{
    decltype(&CreateToolhelp32Snapshot) capture = &CreateToolhelp32Snapshot;
    decltype(&Process32FirstW) first = &Process32FirstW;
    decltype(&Process32NextW) next = &Process32NextW;
};

struct command_output
{
    static void print_table(std::string_view table)
    {
        std::print("{}", table);
    }
    static auto flush_stream(std::FILE* stream) -> int
    {
        return std::fflush(stream);
    }

    void (*print)(std::string_view) = &print_table;
    int (*flush)(std::FILE*) = &flush_stream;
};

auto run_command(tool_help api, command_output output) -> int;
