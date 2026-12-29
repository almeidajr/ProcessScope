#include "capture_failure.h"
#include "collection.h"
#include "collection_detail.h"
#include "native_record.h"
#include "snapshot.h"
#include "table.h"
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#ifdef _DEBUG
#include <crtdbg.h>
#endif
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <winternl.h>

static auto working_set_of(const process_row& row) -> std::optional<std::uint64_t>
{
    return row.memory.transform([](const auto& memory) { return memory.working_set; });
}

static auto private_bytes_of(const process_row& row) -> std::optional<std::uint64_t>
{
    return row.memory.transform([](const auto& memory) { return memory.private_bytes; });
}

TEST(native_capture, owns_exact_counters_and_names_after_source_is_cleared)
{
    std::array<test_record, 2> source{};
    auto& first = source.front();
    first.header.NextEntryOffset = sizeof(test_record);
    populate(first, UINT32_MAX, L"é漢🌍\x{D800}\t\x{DC00}.exe");
    first.header.WorkingSetSize = UINT64_MAX;
    first.header.PrivatePageCount = 1;
    const auto result = collection_detail::interpret_processes(std::as_bytes(std::span(source)), sizeof(source));
    ASSERT_TRUE(result);
    source = {};
    ASSERT_EQ(result->size(), 2U);
    EXPECT_EQ(working_set_of(result->front()), UINT64_MAX);
    EXPECT_EQ(private_bytes_of(result->front()), 1U);
    EXPECT_EQ(process_table(*result),
              "       PID  Working Set (MiB)  Private Bytes (MiB)  Executable\n"
              "         0               0.00                 0.00  [System Process]\n"
              "4294967295  17592186044416.00                <0.01  é漢🌍\u{fffd}\\u0009\u{fffd}.exe\n");
}

TEST(native_capture, reads_each_creation_time_and_withholds_only_invalid_ones)
{
    constexpr std::array<std::int64_t, 5> raw{INT64_MAX, 0, 1, -1, INT64_MIN};
    constexpr std::size_t creation_time_offset = 32;
    std::array<test_record, raw.size()> source{};
    for (auto&& [record, value] : std::views::zip(source, raw))
    {
        record.header.NextEntryOffset = sizeof(test_record);
        populate(record, 4, L"same.exe");
        record.header.WorkingSetSize = 1;
        set_reserved<creation_time_offset>(record, value);
    }
    source.back().header.NextEntryOffset = 0;
    const auto result = collection_detail::interpret_processes(std::as_bytes(std::span(source)), sizeof(source));
    ASSERT_TRUE(result);
    source = {};
    constexpr std::array<std::optional<std::int64_t>, raw.size()> expected{INT64_MAX, std::nullopt, 1, std::nullopt,
                                                                           std::nullopt};
    EXPECT_TRUE(std::ranges::equal(*result, expected, {}, &process_row::creation_time, std::identity{}));
    for (const auto& row : *result)
    {
        EXPECT_EQ(row.info.executable, "same.exe");
        EXPECT_EQ(working_set_of(row), 1U);
    }
}

TEST(native_capture, reads_cpu_times_and_withholds_only_negative_ones)
{
    constexpr std::size_t creation_time_offset = 32;
    constexpr std::size_t user_time_offset = 40;
    constexpr std::size_t kernel_time_offset = 48;
    std::array<test_record, 3> source{};
    for (auto& record : source)
    {
        record.header.NextEntryOffset = sizeof(test_record);
        populate(record, 4, L"same.exe");
        record.header.WorkingSetSize = 1;
        set_reserved<creation_time_offset>(record, 1);
    }
    source.back().header.NextEntryOffset = 0;
    set_reserved<user_time_offset>(source.at(0), INT64_MAX);
    set_reserved<kernel_time_offset>(source.at(0), 0);
    set_reserved<user_time_offset>(source.at(1), -1);
    set_reserved<kernel_time_offset>(source.at(1), 2);
    set_reserved<user_time_offset>(source.at(2), 3);
    set_reserved<kernel_time_offset>(source.at(2), INT64_MIN);
    const auto result = collection_detail::interpret_processes(std::as_bytes(std::span(source)), sizeof(source));
    ASSERT_TRUE(result);
    source = {};
    using times = std::array<std::optional<std::int64_t>, 3>;
    constexpr times user{INT64_MAX, std::nullopt, 3};
    constexpr times kernel{0, 2, std::nullopt};
    EXPECT_TRUE(std::ranges::equal(*result, user, {}, &process_row::user_time, std::identity{}));
    EXPECT_TRUE(std::ranges::equal(*result, kernel, {}, &process_row::kernel_time, std::identity{}));
    EXPECT_TRUE(std::ranges::all_of(
        *result, [](const auto& row) { return row.creation_time == 1 && working_set_of(row) == 1; }, std::identity{}));
}

static void expect_invalid(std::span<const std::byte> buffer, std::size_t used, validation_error reason)
{
    const auto result = collection_detail::interpret_processes(buffer, used);
    ASSERT_FALSE(result);
    EXPECT_EQ(std::get<validation_error>(result.error()), reason);
}

TEST(native_capture, rejects_a_bad_record_even_after_a_valid_one)
{
    using enum validation_error;
    std::array<test_record, 2> data{};
    const auto buffer = std::as_bytes(std::span(data));
    data.front().header.NextEntryOffset = sizeof(test_record);
    auto& record = data.back().header;
    populate(data.back(), UINT64_MAX, L"over.exe");
    expect_invalid(buffer, buffer.size(), pid_out_of_range);
    populate(data.back(), 2, L"bad.exe");
    ASSERT_TRUE(collection_detail::interpret_processes(buffer, buffer.size()));
    expect_invalid(buffer, 0, invalid_result_length);
    expect_invalid(buffer, buffer.size() + 1, invalid_result_length);
    expect_invalid(buffer, sizeof(test_record) + sizeof(record) - 1, truncated_record);
    expect_invalid(buffer, sizeof(test_record), truncated_record);
    for (const ULONG offset :
         std::array<ULONG, 4>{1UL, sizeof(record) - 8UL, sizeof(record) + 1UL, sizeof(test_record) + 8UL})
    {
        record.NextEntryOffset = offset;
        expect_invalid(buffer, buffer.size(), invalid_offset);
    }
    record.NextEntryOffset = sizeof(test_record);
    expect_invalid(buffer, buffer.size(), truncated_record);
    record.NextEntryOffset = 0;
    record.NumberOfThreads = UINT32_MAX;
    expect_invalid(buffer, buffer.size(), invalid_thread_count);
    record.NumberOfThreads = 1;
    expect_invalid(buffer, buffer.size(), invalid_name_range);
    record.NumberOfThreads = 0;
    auto& name = record.ImageName;
    const auto valid = name;
    name.Length--;
    expect_invalid(buffer, buffer.size(), invalid_name_range);
    name = valid;
    name.MaximumLength = 2;
    expect_invalid(buffer, buffer.size(), invalid_name_range);
    name = valid;
    ++name.MaximumLength;
    expect_invalid(buffer, buffer.size(), invalid_name_range);
    name = valid;
    name.Buffer = nullptr;
    expect_invalid(buffer, buffer.size(), invalid_name_range);
    name.Buffer = data.front().name.data();
    expect_invalid(buffer, buffer.size(), invalid_name_range);
    name.Buffer = std::bit_cast<wchar_t*>(std::bit_cast<std::uintptr_t>(valid.Buffer) + 1);
    expect_invalid(buffer, buffer.size(), invalid_name_range);
    name.Buffer = &data.back().name.back();
    expect_invalid(buffer, buffer.size(), invalid_name_range);
}

static constexpr unsigned max_attempts = 8;
static constexpr ULONG limit = 64UL * 1024 * 1024;
static constexpr auto mismatch = static_cast<NTSTATUS>(0xc0000004UL);

namespace
{
struct query_script
{
    unsigned attempts{};
    unsigned fallbacks{};
    unsigned succeed_on = 8;
    ULONG hint = limit;
    NTSTATUS failure = mismatch;
};

} // namespace
static auto script() -> query_script&
{
    static query_script current;
    return current;
}

static auto scripted_query(SYSTEM_INFORMATION_CLASS kind, auto* buffer, ULONG capacity, ULONG* used) -> NTSTATUS
{
    EXPECT_EQ(kind, SystemProcessInformation);
    EXPECT_LE(capacity, limit);
    auto& current = script();
    if (current.attempts == 0)
    {
        constexpr ULONG initial = 64UL * 1024;
        EXPECT_EQ(capacity, initial);
    }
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
        return 0;
    }
    *used = current.attempts == max_attempts - 1 || current.succeed_on == 0 ? current.hint : 0;
    return current.failure;
}

static auto reject_fallback(DWORD /*flags*/, DWORD /*pid*/) -> HANDLE
{
    ++script().fallbacks;
    SetLastError(ERROR_ACCESS_DENIED);
    return INVALID_HANDLE_VALUE;
}

static auto controlled_api() -> collection_detail::collection_api
{
    return {.resolve = [](HMODULE) -> collection_detail::native_query { return scripted_query; },
            .fallback = {.capture = &reject_fallback}};
}

static auto reused_pid_query(HMODULE /*ntdll*/) -> collection_detail::native_query
{
    return [](SYSTEM_INFORMATION_CLASS, auto* buffer, ULONG, ULONG* used) -> NTSTATUS {
        auto* row = std::construct_at(static_cast<test_record*>(buffer));
        populate(*row, 2, L"brief.exe");
        const bool is_original = ++script().attempts == 1;
        row->header.WorkingSetSize = is_original ? 1 : 0;
        row->header.PrivatePageCount = is_original ? 0 : 1;
        *used = sizeof(test_record);
        return 0;
    };
}

TEST(collection, keeps_original_counters_after_exit_and_same_name_pid_reuse)
{
    script() = {};
    auto api = controlled_api();
    api.resolve = reused_pid_query;
    const auto original = collection_detail::collect_processes(api);
    EXPECT_EQ(script().attempts, 1U);
    const auto replacement = collection_detail::collect_processes(api);
    ASSERT_TRUE(original && replacement);
    EXPECT_TRUE(
        process_table(replacement->rows).ends_with("         2               0.00                <0.01  brief.exe\n"));
    EXPECT_TRUE(
        process_table(original->rows).ends_with("         2              <0.01                 0.00  brief.exe\n"));
    EXPECT_EQ(script().attempts, 2U);
    EXPECT_EQ(script().fallbacks, 0U);
}

TEST(collection, accepts_only_last_membership_at_attempt_and_buffer_limits)
{
    script() = {};
    const auto result = collection_detail::collect_processes(controlled_api());
    ASSERT_TRUE(result);
    EXPECT_EQ(script().attempts, max_attempts);
    EXPECT_EQ(script().fallbacks, 0U);
    const auto& rows = result->rows;
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows.front().info.pid, max_attempts);
    EXPECT_TRUE(rows.front().info.executable.empty());
    EXPECT_EQ(working_set_of(rows.front()), UINT64_MAX);
    EXPECT_EQ(private_bytes_of(rows.front()), 1U);
}

static void expect_snapshot_denied(const capture_failure& failure)
{
    const auto fallback = std::get<windows_failure>(failure);
    EXPECT_EQ(fallback.operation, windows_operation::create_snapshot);
    EXPECT_EQ(fallback.error, ERROR_ACCESS_DENIED);
}

static void expect_rejected(query_script scenario, unsigned attempts, native_operation operation)
{
    script() = scenario;
    const auto result = collection_detail::collect_processes(controlled_api());
    ASSERT_FALSE(result);
    EXPECT_EQ(script().attempts, attempts);
    EXPECT_EQ(script().fallbacks, 1U);
    EXPECT_EQ(std::get<native_failure>(result.error().native).operation, operation);
    EXPECT_EQ(std::get<native_failure>(result.error().native).status, scenario.failure);
    expect_snapshot_denied(result.error().fallback);
}

TEST(collection, stops_at_limits_and_preserves_both_errors)
{
    using enum native_operation;
    expect_rejected({.succeed_on = 0, .hint = 0}, max_attempts, retry_exhaustion);
    expect_rejected({.succeed_on = 0, .hint = limit + 1}, 1U, capacity_limit);
    expect_rejected({.succeed_on = 0, .hint = limit}, 2U, capacity_limit);
    constexpr auto denied = static_cast<NTSTATUS>(0xc0000022UL);
    expect_rejected({.succeed_on = 0, .failure = denied}, 1U, query);
}

#ifdef _DEBUG
TEST(collection, releases_query_buffers_on_success_and_failure)
{
    for (const auto succeed_on : {max_attempts, 0U})
    {
        script() = {.succeed_on = succeed_on};
        _CrtMemState before{};
        _CrtMemState after{};
        _CrtMemCheckpoint(&before);
        const bool was_collected = collection_detail::collect_processes(controlled_api()).has_value();
        _CrtMemCheckpoint(&after);
        EXPECT_EQ(was_collected, succeed_on != 0);
        EXPECT_EQ(std::get<_NORMAL_BLOCK>(std::to_array(after.lSizes)),
                  std::get<_NORMAL_BLOCK>(std::to_array(before.lSizes)));
    }
}
#endif
