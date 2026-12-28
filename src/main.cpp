#include "command.h"
#include <cstdlib>

auto main() -> int
try
{
    return run_command({}, {});
}
catch (...)
{
    return EXIT_FAILURE;
}
