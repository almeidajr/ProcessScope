#include "command.h"
#include "collection.h"
#include "snapshot.h"
#include "table.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <print>
#include <system_error>
#include <utility>
#include <vector>

auto run_command(tool_help api, command_output output) -> int
{
    auto result = collect_processes(api);
    if (!result)
    {
        const auto& [operation, error] = result.error();
        std::println(stderr, "{} failed (Windows error {})", operation, error);
        return EXIT_FAILURE;
    }
    const auto table = process_table(std::get<std::vector<process_info>>(std::move(*result)));
    try
    {
        output.print(table);
    }
    catch (const std::system_error& failure)
    {
        std::println(stderr, "print failed: {}", failure.what());
        return EXIT_FAILURE;
    }
    if (output.flush(stdout) != 0)
    {
        const int flush_error = errno;
        std::println(stderr, "flush failed (errno {})", flush_error);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
