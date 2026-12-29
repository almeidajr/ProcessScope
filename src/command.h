#pragma once
#include "monitoring.h"
#include <cstdio>
#include <functional>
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
    static auto flush_stdout() -> int
    {
        return std::fflush(stdout);
    }
    static void print_diagnostic(std::string_view text)
    {
        std::print(stderr, "{}", text);
    }

    std::function<void(std::string_view)> print = &print_table;
    // Returns nonzero and sets errno on failure.
    std::function<int()> flush = &flush_stdout;
    std::function<void(std::string_view)> diagnose = &print_diagnostic;
};

auto run_command(std::span<const char* const> arguments, std::stop_source cancellation, const command_output& output,
                 const monitoring_api& api) -> int;
