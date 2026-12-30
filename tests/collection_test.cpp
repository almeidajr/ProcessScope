#include "capture_failure.h"
#include "collection.h"
#include "collection_detail.h"
#include "native_record.h"
#include "snapshot.h"
#include <gtest/gtest.h>

#include <TlHelp32.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <process.h>
#include <string>
#include <wil/resource.h>
#include <winternl.h>

static auto missing_module(LPCWSTR /*name*/) -> HMODULE
{
    SetLastError(ERROR_MOD_NOT_FOUND);
    return nullptr;
}

static auto missing_query(HMODULE /*ntdll*/) -> collection_detail::native_query
{
    SetLastError(ERROR_PROC_NOT_FOUND);
    return nullptr;
}

static constexpr windows_failure missing_export{.operation = windows_operation::resolve_export,
                                                .error = ERROR_PROC_NOT_FOUND};

static auto event_name() -> std::wstring
{
    return std::format(L"ProcessScope-test-{}", _getpid());
}

static void expect_closed_snapshot()
{
    const wil::unique_handle remaining{OpenEventW(SYNCHRONIZE, FALSE, event_name().c_str())};
    EXPECT_FALSE(remaining);
}

static void expect_rejected_entry(collection_detail::tool_help api, windows_operation operation, DWORD code)
{
    const auto result = collection_detail::collect_processes({.resolve = missing_query, .fallback = api});
    ASSERT_FALSE(result);
    const auto failure = std::get<windows_failure>(result.error().fallback);
    EXPECT_EQ(failure.operation, operation);
    EXPECT_EQ(failure.error, code);
    expect_closed_snapshot();
}

static auto fail_capture(DWORD /*flags*/, DWORD /*pid*/) -> HANDLE
{
    SetLastError(ERROR_ACCESS_DENIED);
    return INVALID_HANDLE_VALUE;
}

static auto test_handle(DWORD /*flags*/, DWORD /*pid*/) -> HANDLE
{
    return CreateEventW(nullptr, FALSE, FALSE, event_name().c_str());
}

template <DWORD code> static auto fail_entry(HANDLE /*snapshot*/, PROCESSENTRY32W* /*entry*/) -> BOOL
{
    SetLastError(code);
    return FALSE;
}

static auto first_row(HANDLE /*snapshot*/, PROCESSENTRY32W* entry) -> BOOL
{
    entry->th32ProcessID = 2;
    std::ranges::copy(L"brief.exe", std::begin(entry->szExeFile));
    return TRUE;
}

TEST(collection, rejects_failed_first_entry_and_discards_partial_lists)
{
    using enum windows_operation;
    expect_rejected_entry({.capture = test_handle, .first = fail_entry<ERROR_NO_MORE_FILES>}, first_entry,
                          ERROR_NO_MORE_FILES);
    expect_rejected_entry({.capture = test_handle, .first = fail_entry<ERROR_INVALID_HANDLE>}, first_entry,
                          ERROR_INVALID_HANDLE);
    expect_rejected_entry({.capture = test_handle, .first = first_row, .next = fail_entry<ERROR_INVALID_HANDLE>},
                          next_entry, ERROR_INVALID_HANDLE);
}

static auto next_row(HANDLE handle, PROCESSENTRY32W* entry) -> BOOL
{
    if (entry->th32ProcessID == 2)
    {
        entry->th32ProcessID = 1;
        std::ranges::copy(L"other.exe", std::begin(entry->szExeFile));
        return TRUE;
    }
    return fail_entry<ERROR_NO_MORE_FILES>(handle, entry);
}

static auto idle_entry(HANDLE /*snapshot*/, PROCESSENTRY32W* /*entry*/) -> BOOL
{
    return TRUE;
}

TEST(collection, names_an_unnamed_idle_process)
{
    const auto result = collection_detail::collect_processes(
        {.get_module = missing_module,
         .fallback = {.capture = test_handle, .first = &idle_entry, .next = fail_entry<ERROR_NO_MORE_FILES>}});
    ASSERT_TRUE(result);
    constexpr windows_failure missing{.operation = windows_operation::lookup_module, .error = ERROR_MOD_NOT_FOUND};
    EXPECT_EQ(result->cause, capture_failure{missing});
    const auto& rows = result->rows;
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows.front().info.executable, "[System Process]");
}

TEST(collection, owns_names_after_entry_reuse_and_closes_the_snapshot)
{
    const auto result = collection_detail::collect_processes(
        {.resolve = missing_query, .fallback = {.capture = test_handle, .first = first_row, .next = &next_row}});
    ASSERT_TRUE(result);
    expect_closed_snapshot();
    EXPECT_EQ(result->cause, capture_failure{missing_export});
    const auto& rows = result->rows;
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_TRUE(std::ranges::any_of(
        rows, [](const auto& row) -> bool { return row.info.pid == 2 && row.info.executable == "brief.exe"; },
        std::identity{}));
    EXPECT_TRUE(std::ranges::any_of(
        rows, [](const auto& row) -> bool { return row.info.pid == 1 && row.info.executable == "other.exe"; },
        std::identity{}));
}

static auto unicode_row(HANDLE /*snapshot*/, PROCESSENTRY32W* entry) -> BOOL
{
    entry->th32ProcessID = 2;
    std::ranges::copy(L"é漢🌍\x{D800}\t\x{DC00}\u{85}\u{2028}.exe", std::begin(entry->szExeFile));
    return TRUE;
}

static auto unicode_query(HMODULE /*ntdll*/) -> collection_detail::native_query
{
    return [](SYSTEM_INFORMATION_CLASS, auto* buffer, ULONG, ULONG* used) -> NTSTATUS {
        auto* row = std::construct_at(static_cast<test_record*>(buffer));
        populate(*row, 2, L"é漢🌍\x{D800}\t\x{DC00}\u{85}\u{2028}.exe");
        row->header.PrivatePageCount = 1;
        *used = sizeof(test_record);
        return 0;
    };
}

static auto zero_and_nonzero_memory_query(HMODULE /*ntdll*/) -> collection_detail::native_query
{
    return [](SYSTEM_INFORMATION_CLASS, auto* buffer, ULONG, ULONG* used) -> NTSTATUS {
        using records = std::array<SYSTEM_PROCESS_INFORMATION, 2>;
        auto* rows = std::construct_at(static_cast<records*>(buffer));
        rows->front().NextEntryOffset = sizeof(SYSTEM_PROCESS_INFORMATION);
        rows->back().WorkingSetSize = 1;
        *used = sizeof(records);
        return 0;
    };
}

static auto has_memory(const process_row& row) -> bool
{
    return row.memory.has_value();
}

TEST(collection, returns_memory_for_every_native_row_and_no_cause)
{
    const auto native = collection_detail::collect_processes({.resolve = zero_and_nonzero_memory_query});
    ASSERT_TRUE(native);
    EXPECT_FALSE(native->cause);
    EXPECT_EQ(native->rows.size(), 2U);
    EXPECT_TRUE(std::ranges::all_of(native->rows, has_memory, std::identity{}));
}

TEST(collection, returns_a_cause_and_no_memory_for_any_fallback_row)
{
    const auto fallback = collection_detail::collect_processes(
        {.resolve = missing_query, .fallback = {.capture = test_handle, .first = first_row, .next = &next_row}});
    ASSERT_TRUE(fallback);
    EXPECT_TRUE(fallback->cause);
    EXPECT_EQ(fallback->rows.size(), 2U);
    EXPECT_TRUE(std::ranges::none_of(fallback->rows, has_memory, std::identity{}));
}

static constexpr auto unicode_name = "é漢🌍\u{fffd}\t\u{fffd}\u{85}\u{2028}.exe";

TEST(composition, collects_measured_rows_without_a_cause)
{
    const auto result = collection_detail::collect_processes({.resolve = unicode_query});
    ASSERT_TRUE(result);
    EXPECT_FALSE(result->cause);
    ASSERT_EQ(result->rows.size(), 1U);
    const auto& row = result->rows.front();
    EXPECT_EQ(row.info.pid, 2U);
    EXPECT_EQ(row.info.executable, unicode_name);
    EXPECT_EQ(working_set_of(row), 0U);
    EXPECT_EQ(private_bytes_of(row), 1U);
}

static auto corrupt_query(HMODULE /*ntdll*/) -> collection_detail::native_query
{
    return [](SYSTEM_INFORMATION_CLASS, auto* buffer, ULONG, ULONG* used) -> NTSTATUS {
        using records = std::array<SYSTEM_PROCESS_INFORMATION, 2>;
        auto* rows = std::construct_at(static_cast<records*>(buffer));
        rows->front().NextEntryOffset = sizeof(SYSTEM_PROCESS_INFORMATION);
        rows->back().UniqueProcessId = INVALID_HANDLE_VALUE;
        *used = sizeof(records);
        return 0;
    };
}

TEST(composition, discards_all_native_rows_before_fresh_fallback)
{
    const auto result = collection_detail::collect_processes(
        {.resolve = corrupt_query,
         .fallback = {.capture = test_handle, .first = unicode_row, .next = fail_entry<ERROR_NO_MORE_FILES>}});
    ASSERT_TRUE(result);
    EXPECT_EQ(result->cause, capture_failure{validation_error::pid_out_of_range});
    ASSERT_EQ(result->rows.size(), 1U);
    const auto& row = result->rows.front();
    EXPECT_EQ(row.info.pid, 2U);
    EXPECT_EQ(row.info.executable, unicode_name);
    EXPECT_FALSE(row.memory);
    expect_closed_snapshot();
}

static auto denied_query(SYSTEM_INFORMATION_CLASS /*kind*/, auto* /*buffer*/, ULONG /*capacity*/, ULONG* /*used*/)
    -> NTSTATUS
{
    constexpr auto access_denied = static_cast<NTSTATUS>(0xc0000022UL);
    return access_denied;
}

TEST(composition, returns_query_status_and_tool_help_error)
{
    const auto resolve_denied = [](HMODULE) -> collection_detail::native_query { return denied_query; };
    const auto result =
        collection_detail::collect_processes({.resolve = resolve_denied, .fallback = {.capture = fail_capture}});
    ASSERT_FALSE(result);
    constexpr native_failure query_denied{.operation = native_operation::query,
                                          .status = static_cast<std::int32_t>(0xc0000022UL)};
    constexpr windows_failure capture_denied{.operation = windows_operation::create_snapshot,
                                             .error = ERROR_ACCESS_DENIED};
    EXPECT_EQ(result.error(), (collection_failure{.native = query_denied, .fallback = capture_denied}));
}
