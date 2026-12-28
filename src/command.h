#pragma once
#include "collection.h"
#include <cstdio>
#include <print>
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

auto run_command(const collection_api& api, command_output output) -> int;
