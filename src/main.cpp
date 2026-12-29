#include "command.h"
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <ranges>
#include <span>
#include <stop_token>
#include <tuple>

auto main(int argc, char* argv[]) -> int
try
{
    const auto arguments = std::span<const char* const>{argv, static_cast<std::size_t>(argc)} | std::views::drop(1);
    return run_command(arguments, std::stop_source{}, {}, {});
}
catch (...)
{
    std::ignore = std::fputs("ProcessScope stopped after an unexpected error.\n", stderr);
    return EXIT_FAILURE;
}
