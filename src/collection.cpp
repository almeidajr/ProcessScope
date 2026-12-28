#include "collection.h"
#include "snapshot.h"
#include <TlHelp32.h>
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <iterator>
#include <libloaderapi.h>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <wil/resource.h>
#include <winternl.h>

static auto make_process_info(std::uint32_t pid, std::wstring_view name) -> std::expected<process_info, capture_failure>
{
    if (name.empty())
    {
        return process_info{.pid = pid, .executable = pid == 0 ? "[System Process]" : ""};
    }
    constexpr auto max_bytes_per_unit = 3U;
    std::string text(name.size() * max_bytes_per_unit, '\0');
    const int size = WideCharToMultiByte(CP_UTF8, 0, name.data(), static_cast<int>(name.size()), text.data(),
                                         static_cast<int>(text.size()), nullptr, nullptr);
    if (size == 0)
    {
        return std::unexpected(capture_failure{.operation = "WideCharToMultiByte", .error = GetLastError()});
    }
    text.resize(static_cast<std::size_t>(size), '\0');
    return process_info{.pid = pid, .executable = std::move(text)};
}

static auto collect_fallback(tool_help api) -> std::expected<process_snapshot, capture_failure>
{
    const wil::unique_tool_help_snapshot snapshot{api.capture(TH32CS_SNAPPROCESS, 0)};
    if (!snapshot)
    {
        return std::unexpected(capture_failure{.operation = "CreateToolhelp32Snapshot", .error = GetLastError()});
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (api.first(snapshot.get(), &entry) == FALSE)
    {
        return std::unexpected(capture_failure{.operation = "Process32FirstW", .error = GetLastError()});
    }
    std::vector<process_info> rows;
    for (;;)
    {
        auto row = make_process_info(entry.th32ProcessID, std::data(entry.szExeFile));
        if (!row)
        {
            return std::unexpected(row.error());
        }
        rows.push_back(std::move(*row));
        if (api.next(snapshot.get(), &entry) == FALSE)
        {
            break;
        }
    }
    if (const auto error = GetLastError(); error != ERROR_NO_MORE_FILES)
    {
        return std::unexpected(capture_failure{.operation = "Process32NextW", .error = error});
    }
    return rows;
}

auto resolve_query(HMODULE ntdll) -> native_query
{
    // NOLINTNEXTLINE(bugprone-bitwise-pointer-cast): GetProcAddress returns a generic function pointer.
    return std::bit_cast<native_query>(GetProcAddress(ntdll, "NtQuerySystemInformation"));
}

static auto collect_native(const collection_api& api) -> std::expected<std::vector<measured_process>, capture_failure>
{
    auto* const ntdll = api.get_module(L"ntdll.dll");
    if (ntdll == nullptr)
    {
        return std::unexpected(capture_failure{.operation = "GetModuleHandleW(ntdll.dll)", .error = GetLastError()});
    }
    const auto query = api.resolve(ntdll);
    if (query == nullptr)
    {
        return std::unexpected(
            capture_failure{.operation = "GetProcAddress(NtQuerySystemInformation)", .error = GetLastError()});
    }
    constexpr ULONG initial = 64UL * 1024;
    constexpr ULONG limit = 64UL * 1024 * 1024;
    constexpr unsigned max_attempts = 8;
    constexpr auto mismatch = static_cast<NTSTATUS>(0xc0000004UL);
    ULONG capacity = initial;
    for (unsigned attempt = 0; attempt < max_attempts; ++attempt)
    {
        // Request an uninitialized buffer of exactly the native query capacity.
        // NOLINTNEXTLINE(cppcoreguidelines-avoid-c-arrays,hicpp-avoid-c-arrays,modernize-avoid-c-arrays)
        auto buffer = std::make_unique_for_overwrite<std::byte[]>(capacity);
        ULONG used = 0;
        const auto status = query(SystemProcessInformation, buffer.get(), capacity, &used);
        if (status == 0)
        {
            return interpret_processes({buffer.get(), capacity}, used);
        }
        if (status != mismatch)
        {
            return std::unexpected(capture_failure{.operation = "NtQuerySystemInformation", .status = status});
        }
        if (used > limit || capacity == limit)
        {
            return std::unexpected(
                capture_failure{.operation = "NtQuerySystemInformation exceeded 64 MiB", .status = status});
        }
        capacity = std::min(limit, std::max(capacity * 2, used + initial));
    }
    return std::unexpected(
        capture_failure{.operation = "NtQuerySystemInformation exhausted eight attempts", .status = mismatch});
}

auto collect_processes(const collection_api& api) -> std::expected<collection_result, collection_failure>
{
    auto native = collect_native(api);
    if (native)
    {
        return collection_result{.snapshot = std::move(*native)};
    }
    const auto& failure = native.error();
    auto fallback = collect_fallback(api.fallback);
    if (!fallback)
    {
        return std::unexpected(collection_failure{.native = failure, .fallback = fallback.error()});
    }
    return collection_result{.snapshot = std::move(*fallback), .warning = failure};
}

static auto is_valid_name(UNICODE_STRING name, std::span<const std::byte> storage) -> bool
{
    if (name.MaximumLength == 0)
    {
        return name.Length == 0;
    }
    const auto address = std::bit_cast<std::uintptr_t>(name.Buffer);
    const auto first = std::bit_cast<std::uintptr_t>(storage.data());
    return name.Length <= name.MaximumLength && name.Length % sizeof(wchar_t) == 0 &&
           name.MaximumLength % sizeof(wchar_t) == 0 && address % alignof(wchar_t) == 0 && address >= first &&
           name.MaximumLength <= storage.size() && address - first <= storage.size() - name.MaximumLength;
}

auto interpret_processes(std::span<const std::byte> buffer, std::size_t used)
    -> std::expected<std::vector<measured_process>, capture_failure>
{
    if (used == 0 || used > buffer.size())
    {
        return std::unexpected(capture_failure{.operation = "invalid native result length"});
    }
    std::vector<measured_process> rows;
    auto remaining = buffer.first(used);
    for (;;)
    {
        SYSTEM_PROCESS_INFORMATION record{};
        if (remaining.size() < sizeof(record))
        {
            return std::unexpected(capture_failure{.operation = "truncated native process record"});
        }
        std::memcpy(&record, remaining.data(), sizeof(record));
        const auto offset = record.NextEntryOffset;
        const auto length = offset == 0 ? remaining.size() : offset;
        if (length < sizeof(record) || length > remaining.size() || offset % alignof(SYSTEM_PROCESS_INFORMATION) != 0)
        {
            return std::unexpected(capture_failure{.operation = "invalid native record offset"});
        }
        const auto data_start = sizeof(record) + (record.NumberOfThreads * sizeof(SYSTEM_THREAD_INFORMATION));
        if (data_start > length)
        {
            return std::unexpected(capture_failure{.operation = "invalid native thread count"});
        }
        const auto pid = std::bit_cast<std::uintptr_t>(record.UniqueProcessId);
        if (pid > UINT32_MAX)
        {
            return std::unexpected(capture_failure{.operation = "native PID out of range"});
        }
        const auto name = record.ImageName;
        if (!is_valid_name(name, remaining.subspan(data_start, length - data_start)))
        {
            return std::unexpected(capture_failure{.operation = "invalid native executable name range"});
        }
        auto info = make_process_info(static_cast<std::uint32_t>(pid),
                                      name.Length != 0 ? std::wstring_view{name.Buffer, name.Length / sizeof(wchar_t)}
                                                       : std::wstring_view{});
        if (!info)
        {
            return std::unexpected(info.error());
        }
        rows.push_back({.info = std::move(*info),
                        .memory = {.working_set = record.WorkingSetSize, .private_bytes = record.PrivatePageCount}});
        if (record.NextEntryOffset == 0)
        {
            return rows;
        }
        remaining = remaining.subspan(offset, remaining.size() - offset);
    }
}
