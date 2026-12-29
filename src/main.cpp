#include "collection.h"
#include "command.h"
#include <cstdlib>

auto main() -> int
try
{
    return run_command(collect_processes(), {});
}
catch (...)
{
    return EXIT_FAILURE;
}
