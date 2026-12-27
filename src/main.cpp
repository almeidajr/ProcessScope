#include <cstdlib>
#include <print>

auto main() -> int
try
{
    std::println("Hello CMake.");
    return EXIT_SUCCESS;
}
catch (...)
{
    return EXIT_FAILURE;
}
