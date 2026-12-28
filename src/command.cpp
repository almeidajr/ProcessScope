#include "command.h"
#include "table.h"
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <print>
#include <string_view>
#include <system_error>
#include <tlhelp32.h>
#include <utility>
#include <vector>
#include <wil/resource.h>

static auto report_failure(std::string_view operation, DWORD error) -> int
{
    std::println(stderr, "{} failed (Windows error {})", operation, error);
    return EXIT_FAILURE;
}

auto run_command(tool_help api) -> int
{
    return run_command(api, {});
}

auto run_command(tool_help api, command_output output) -> int
{
    const wil::unique_tool_help_snapshot snapshot{api.capture(TH32CS_SNAPPROCESS, 0)};
    if (!snapshot)
    {
        return report_failure("CreateToolhelp32Snapshot", GetLastError());
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (api.first(snapshot.get(), &entry) == FALSE)
    {
        return report_failure("Process32FirstW", GetLastError());
    }
    std::vector<process_row> rows;
    for (;;)
    {
        std::array<char, MAX_PATH * 3> name{};
        const int size = WideCharToMultiByte(CP_UTF8, 0, std::data(entry.szExeFile), -1, name.data(),
                                             static_cast<int>(name.size()), nullptr, nullptr);
        if (size == 0)
        {
            return report_failure("WideCharToMultiByte", GetLastError());
        }
        rows.emplace_back(entry.th32ProcessID, name.data());
        if (api.next(snapshot.get(), &entry) == FALSE)
        {
            break;
        }
    }
    const auto error = GetLastError();
    if (error != ERROR_NO_MORE_FILES)
    {
        return report_failure("Process32NextW", error);
    }
    const auto table = process_table(std::move(rows));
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
