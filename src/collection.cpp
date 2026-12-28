#include "collection.h"
#include "snapshot.h"
#include <TlHelp32.h>
#include <array>
#include <expected>
#include <iterator>
#include <vector>
#include <wil/resource.h>

auto collect_processes(tool_help api) -> std::expected<process_snapshot, collection_failure>
{
    const wil::unique_tool_help_snapshot snapshot{api.capture(TH32CS_SNAPPROCESS, 0)};
    if (!snapshot)
    {
        return std::unexpected(collection_failure{.operation = "CreateToolhelp32Snapshot", .error = GetLastError()});
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (api.first(snapshot.get(), &entry) == FALSE)
    {
        return std::unexpected(collection_failure{.operation = "Process32FirstW", .error = GetLastError()});
    }
    std::vector<process_info> rows;
    for (;;)
    {
        std::array<char, MAX_PATH * 3> name{};
        if (WideCharToMultiByte(CP_UTF8, 0, std::data(entry.szExeFile), -1, name.data(), static_cast<int>(name.size()),
                                nullptr, nullptr) == 0)
        {
            return std::unexpected(collection_failure{.operation = "WideCharToMultiByte", .error = GetLastError()});
        }
        auto& row = rows.emplace_back(entry.th32ProcessID, name.data());
        if (row.pid == 0 && row.executable.empty())
        {
            row.executable = "[System Process]";
        }
        if (api.next(snapshot.get(), &entry) == FALSE)
        {
            break;
        }
    }
    if (const auto error = GetLastError(); error != ERROR_NO_MORE_FILES)
    {
        return std::unexpected(collection_failure{.operation = "Process32NextW", .error = error});
    }
    return rows;
}
