#pragma once
#include <Windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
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
