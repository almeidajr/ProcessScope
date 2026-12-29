#pragma once
#include "collection.h"
#include "monitoring.h"
#include <cstdio>
#include <print>
#include <span>
#include <stop_token>
#include <string_view>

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

auto run_command(collection_result result, command_output output) -> int;

// Runs the command that the arguments, without the program name, select.
auto run_command(std::span<const char* const> arguments, std::stop_source cancellation, command_output output,
                 const monitoring_api& api) -> int;
