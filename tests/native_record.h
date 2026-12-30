#pragma once
#include "snapshot.h"
#include <Windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string_view>
#include <winternl.h>

constexpr auto name_capacity = 320U;
struct test_record
{
    SYSTEM_PROCESS_INFORMATION header{};
    std::array<wchar_t, name_capacity> name{};
};
inline void populate(test_record& record, std::uintptr_t pid, const std::wstring_view text)
{
    record.header.UniqueProcessId = std::bit_cast<HANDLE>(pid);
    std::ranges::copy(text, record.name.begin());
    record.header.ImageName.Buffer = record.name.data();
    record.header.ImageName.Length = static_cast<USHORT>(text.size() * sizeof(wchar_t));
    record.header.ImageName.MaximumLength = sizeof(record.name);
}
template <std::size_t offset> void set_reserved(test_record& record, std::int64_t value)
{
    const auto bytes = std::bit_cast<std::array<BYTE, sizeof(value)>>(value);
    constexpr auto position = offset - offsetof(SYSTEM_PROCESS_INFORMATION, Reserved1);
    std::ranges::copy(bytes, std::next(std::begin(record.header.Reserved1), static_cast<std::ptrdiff_t>(position)));
}

inline auto working_set_of(const process_row& row) -> std::optional<std::uint64_t>
{
    return row.memory.transform([](const auto& memory) { return memory.working_set; });
}

inline auto private_bytes_of(const process_row& row) -> std::optional<std::uint64_t>
{
    return row.memory.transform([](const auto& memory) { return memory.private_bytes; });
}
