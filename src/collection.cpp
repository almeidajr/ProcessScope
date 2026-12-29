#include "collection.h"
#include "capture_failure.h"
#include "collection_detail.h"
#include "snapshot.h"
#include <TlHelp32.h>
#include <WinBase.h>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <iterator>
#include <memory>
#include <optional>
#include <ratio>
#include <realtimeapiset.h>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <wil/resource.h>
#include <wil/win32_helpers.h>
#include <winternl.h>

namespace collection_detail
{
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
        return std::unexpected(windows_failure{.operation = windows_operation::convert_name, .error = GetLastError()});
    }
    text.resize(static_cast<std::size_t>(size), '\0');
    return process_info{.pid = pid, .executable = std::move(text)};
}

static auto collect_fallback(tool_help api) -> std::expected<listed_processes, capture_failure>
{
    const wil::unique_tool_help_snapshot snapshot{api.capture(TH32CS_SNAPPROCESS, 0)};
    if (!snapshot)
    {
        return std::unexpected(
            windows_failure{.operation = windows_operation::create_snapshot, .error = GetLastError()});
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (api.first(snapshot.get(), &entry) == FALSE)
    {
        return std::unexpected(windows_failure{.operation = windows_operation::first_entry, .error = GetLastError()});
    }
    listed_processes rows;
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
        return std::unexpected(windows_failure{.operation = windows_operation::next_entry, .error = error});
    }
    return rows;
}

auto resolve_query(HMODULE ntdll) -> native_query
{
    return GetProcAddressByFunctionDeclaration(ntdll, NtQuerySystemInformation);
}

static auto collect_native(const collection_api& api) -> std::expected<measured_processes, capture_failure>
{
    auto* const ntdll = api.get_module(L"ntdll.dll");
    if (ntdll == nullptr)
    {
        return std::unexpected(windows_failure{.operation = windows_operation::lookup_module, .error = GetLastError()});
    }
    const auto query = api.resolve(ntdll);
    if (query == nullptr)
    {
        return std::unexpected(
            windows_failure{.operation = windows_operation::resolve_export, .error = GetLastError()});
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
            return std::unexpected(native_failure{.operation = native_operation::query, .status = status});
        }
        if (used > limit || capacity == limit)
        {
            return std::unexpected(native_failure{.operation = native_operation::capacity_limit, .status = status});
        }
        capacity = std::min(limit, std::max(capacity * 2, used + initial));
    }
    return std::unexpected(native_failure{.operation = native_operation::retry_exhaustion, .status = mismatch});
}

auto collect_processes(const collection_api& api) -> collection_result
{
    auto native = collect_native(api);
    if (native)
    {
        return measured_snapshot{.rows = std::move(*native)};
    }
    const auto& failure = native.error();
    auto fallback = collect_fallback(api.fallback);
    if (!fallback)
    {
        return std::unexpected(collection_failure{.native = failure, .fallback = fallback.error()});
    }
    return fallback_snapshot{std::move(*fallback), failure};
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

namespace
{
// The layout behind SYSTEM_PROCESS_INFORMATION::Reserved1, which Windows does not document.
struct reserved_fields
{
    std::array<std::int64_t, 3> unused;
    std::int64_t creation_time;
    std::int64_t user_time;
    std::int64_t kernel_time;
};
} // namespace
static_assert(offsetof(SYSTEM_PROCESS_INFORMATION, Reserved1) + offsetof(reserved_fields, creation_time) ==
              4 * sizeof(std::int64_t));

static auto at_least(std::int64_t minimum, std::int64_t value) -> std::optional<std::int64_t>
{
    return value >= minimum ? std::optional{value} : std::nullopt;
}

auto interpret_processes(std::span<const std::byte> buffer, std::size_t used)
    -> std::expected<measured_processes, capture_failure>
{
    if (used == 0 || used > buffer.size())
    {
        return std::unexpected(validation_error::invalid_result_length);
    }
    measured_processes rows;
    auto remaining = buffer.first(used);
    for (;;)
    {
        SYSTEM_PROCESS_INFORMATION record{};
        if (remaining.size() < sizeof(record))
        {
            return std::unexpected(validation_error::truncated_record);
        }
        std::memcpy(&record, remaining.data(), sizeof(record));
        const auto offset = record.NextEntryOffset;
        const auto length = offset == 0 ? remaining.size() : offset;
        if (length < sizeof(record) || length > remaining.size() || offset % alignof(SYSTEM_PROCESS_INFORMATION) != 0)
        {
            return std::unexpected(validation_error::invalid_offset);
        }
        const auto data_start = sizeof(record) + (record.NumberOfThreads * sizeof(SYSTEM_THREAD_INFORMATION));
        if (data_start > length)
        {
            return std::unexpected(validation_error::invalid_thread_count);
        }
        const auto pid = std::bit_cast<std::uintptr_t>(record.UniqueProcessId);
        if (pid > UINT32_MAX)
        {
            return std::unexpected(validation_error::pid_out_of_range);
        }
        const auto name = record.ImageName;
        if (!is_valid_name(name, remaining.subspan(data_start, length - data_start)))
        {
            return std::unexpected(validation_error::invalid_name_range);
        }
        auto info = make_process_info(static_cast<std::uint32_t>(pid),
                                      name.Length != 0 ? std::wstring_view{name.Buffer, name.Length / sizeof(wchar_t)}
                                                       : std::wstring_view{});
        if (!info)
        {
            return std::unexpected(info.error());
        }
        const auto times = std::bit_cast<reserved_fields>(record.Reserved1);
        rows.push_back({.info = std::move(*info),
                        .memory = {.working_set = record.WorkingSetSize, .private_bytes = record.PrivatePageCount},
                        .creation_time = at_least(1, times.creation_time),
                        .user_time = at_least(0, times.user_time),
                        .kernel_time = at_least(0, times.kernel_time)});
        if (record.NextEntryOffset == 0)
        {
            return rows;
        }
        remaining = remaining.subspan(offset, remaining.size() - offset);
    }
}
} // namespace collection_detail

auto collect_processes() -> collection_result
{
    return collection_detail::collect_processes({});
}

auto active_processor_count() -> std::optional<std::uint32_t>
{
    if (const auto count = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS); count != 0)
    {
        return count;
    }
    return std::nullopt;
}

static auto awake_ticks() -> ULONGLONG
{
    ULONGLONG ticks = 0;
    // Fails only for a null pointer.
    QueryUnbiasedInterruptTime(&ticks);
    return ticks;
}

auto time_asleep() -> std::chrono::steady_clock::duration
{
    using interrupt_ticks = std::chrono::duration<std::int64_t, std::ratio_multiply<std::hecto, std::nano>>;
    while (true)
    {
        const auto awake = awake_ticks();
        ULONGLONG total = 0;
        QueryInterruptTime(&total);
        // Both clocks advance on the same timer tick. Retry when one falls between the reads, so that a delay is not
        // mistaken for sleep.
        if (awake_ticks() == awake)
        {
            return interrupt_ticks{static_cast<std::int64_t>(total - awake)};
        }
    }
}
