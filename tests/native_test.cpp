#include "collection.h"
#include "snapshot.h"
#include "table.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>
#include <span>
#include <string_view>
#include <variant>
#include <vector>
#include <winternl.h>

struct test_record
{
    SYSTEM_PROCESS_INFORMATION header{};
    std::array<wchar_t, 320> name{};

    void populate(std::uintptr_t pid, const std::wstring_view text)
    {
        header.UniqueProcessId = std::bit_cast<HANDLE>(pid);
        std::ranges::copy(text, name.begin());
        header.ImageName.Buffer = name.data();
        header.ImageName.Length = static_cast<USHORT>(text.size() * sizeof(wchar_t));
        header.ImageName.MaximumLength = sizeof(name);
    }
};

TEST(native_capture, owns_exact_counters_and_names_after_exit_and_same_name_pid_reuse)
{
    std::array<test_record, 2> source{};
    auto& first = source.front();
    first.header.NextEntryOffset = sizeof(test_record);
    first.populate(UINT32_MAX, L"é漢🌍\x{D800}\t\x{DC00}.exe");
    first.header.WorkingSetSize = UINT64_MAX;
    first.header.PrivatePageCount = 1;
    const auto result = interpret_processes(std::as_bytes(std::span(source)), sizeof(source));
    ASSERT_TRUE(result);
    first.header.WorkingSetSize = 0;
    first.header.PrivatePageCount = UINT64_MAX;
    source = {};
    ASSERT_EQ(result->size(), 2U);
    EXPECT_EQ(result->front().memory.working_set, UINT64_MAX);
    EXPECT_EQ(result->front().memory.private_bytes, 1U);
    EXPECT_EQ(process_table(*result),
              "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n"
              "         0               0.00                 0.00  [System Process]\n"
              "4294967295  17592186044416.00                <0.01  é漢🌍\u{fffd}\\u0009\u{fffd}.exe\n");
}

TEST(native_capture, rejects_a_bad_record_even_after_a_valid_one)
{
    std::array<test_record, 2> data{};
    const auto buffer = std::as_bytes(std::span(data));
    data.front().header.NextEntryOffset = sizeof(test_record);
    auto& record = data.back().header;
    data.back().populate(UINT64_MAX, L"over.exe");
    ASSERT_FALSE(interpret_processes(buffer, buffer.size()));
    data.back().populate(2, L"bad.exe");
    ASSERT_TRUE(interpret_processes(buffer, buffer.size()));
    EXPECT_FALSE(interpret_processes(buffer, 0));
    EXPECT_FALSE(interpret_processes(buffer, buffer.size() + 1));
    EXPECT_FALSE(interpret_processes(buffer, sizeof(test_record) + sizeof(record) - 1));
    EXPECT_FALSE(interpret_processes(buffer, sizeof(test_record)));
    for (const ULONG offset : std::array<ULONG, 5>{1UL, sizeof(record) - 8UL, sizeof(record) + 1UL, sizeof(test_record),
                                                   sizeof(test_record) + 8UL})
    {
        record.NextEntryOffset = offset;
        EXPECT_FALSE(interpret_processes(buffer, buffer.size()));
    }
    record.NextEntryOffset = 0;
    record.NumberOfThreads = UINT32_MAX;
    EXPECT_FALSE(interpret_processes(buffer, buffer.size()));
    record.NumberOfThreads = 1;
    EXPECT_FALSE(interpret_processes(buffer, buffer.size()));
    record.NumberOfThreads = 0;
    auto& name = record.ImageName;
    const auto valid = name;
    name.Length--;
    EXPECT_FALSE(interpret_processes(buffer, buffer.size()));
    name = valid;
    name.MaximumLength = 2;
    EXPECT_FALSE(interpret_processes(buffer, buffer.size()));
    name = valid;
    ++name.MaximumLength;
    EXPECT_FALSE(interpret_processes(buffer, buffer.size()));
    name = valid;
    name.Buffer = nullptr;
    EXPECT_FALSE(interpret_processes(buffer, buffer.size()));
    name.Buffer = data.front().name.data();
    EXPECT_FALSE(interpret_processes(buffer, buffer.size()));
    name.Buffer = std::bit_cast<wchar_t*>(std::bit_cast<std::uintptr_t>(valid.Buffer) + 1);
    EXPECT_FALSE(interpret_processes(buffer, buffer.size()));
    name.Buffer = &data.back().name.back();
    EXPECT_FALSE(interpret_processes(buffer, buffer.size()));
}

static constexpr ULONG limit = 64UL * 1024 * 1024;
static constexpr auto mismatch = static_cast<NTSTATUS>(0xc0000004UL);

struct query_script
{
    unsigned attempts{};
    unsigned fallbacks{};
    unsigned succeed_on = 8;
    ULONG hint = limit;
    NTSTATUS failure = mismatch;
};

static auto script() -> query_script&
{
    static query_script current;
    return current;
}

static auto scripted_query(SYSTEM_INFORMATION_CLASS kind, void* buffer, ULONG capacity, ULONG* used) -> NTSTATUS
{
    EXPECT_EQ(kind, SystemProcessInformation);
    EXPECT_LE(capacity, limit);
    auto& current = script();
    ++current.attempts;
    test_record record;
    record.header.WorkingSetSize = UINT64_MAX;
    record.header.PrivatePageCount = 1;
    record.header.UniqueProcessId = std::bit_cast<HANDLE>(std::uintptr_t{current.attempts});
    std::memcpy(buffer, &record, sizeof(record));
    if (current.attempts == current.succeed_on)
    {
        *used = sizeof(record);
        EXPECT_EQ(capacity, limit);
        SetLastError(ERROR_ACCESS_DENIED);
        return 0;
    }
    *used = current.attempts == 7 || current.succeed_on == 0 ? current.hint : 0;
    return current.failure;
}

static auto controlled_api() -> collection_api
{
    return {.resolve = []() -> native_query { return scripted_query; },
            .fallback = {.capture = [](DWORD, DWORD) -> HANDLE {
                ++script().fallbacks;
                SetLastError(ERROR_ACCESS_DENIED);
                return INVALID_HANDLE_VALUE;
            }}};
}

TEST(collection, accepts_only_last_membership_at_attempt_and_buffer_limits)
{
    script() = {};
    const auto result = collect_processes(controlled_api());
    ASSERT_TRUE(result);
    EXPECT_FALSE(result->warning);
    EXPECT_EQ(script().attempts, 8U);
    EXPECT_EQ(script().fallbacks, 0U);
    const auto& rows = std::get<std::vector<measured_process>>(result->snapshot);
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows.front().info.pid, 8U);
    EXPECT_TRUE(rows.front().info.executable.empty());
    EXPECT_EQ(rows.front().memory.working_set, UINT64_MAX);
    EXPECT_EQ(rows.front().memory.private_bytes, 1U);
}
