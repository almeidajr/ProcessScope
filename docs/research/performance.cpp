#include "collection.h"
#include "collection_detail.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <print>
#include <string_view>
#include <utility>
#include <vector>

static auto summarize(std::vector<double>& times) -> std::pair<double, double>
{
    assert(times.size() == 200);
    std::ranges::sort(times);
    return {(times[99] + times[100]) / 2, times[189]};
}

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--idle")
    {
        Sleep(60000);
        return 0;
    }
    std::vector<double> reference;
    for (int i = 200; i > 0; --i)
    {
        reference.push_back(i);
    }
    const auto [median, p95] = summarize(reference);
    assert(median == 100.5 && p95 == 190);
    using clock = std::chrono::steady_clock;
    using us = std::chrono::duration<double, std::micro>;
    std::vector<double> collection;
    std::vector<std::size_t> processes;
    std::vector<DWORD> handles;
    for (int i = -10; i < 200; ++i)
    {
        const auto start = clock::now();
        const auto result = collect_processes();
        const auto collected = clock::now();
        if (!result || result->cause)
        {
            std::println(stderr, "Native capture failed");
            return 1;
        }
        if (i >= 0)
        {
            collection.push_back(us(collected - start).count());
            processes.push_back(result->rows.size());
        }
        if (i >= -1)
        {
            DWORD n{};
            if (!GetProcessHandleCount(GetCurrentProcess(), &n))
            {
                std::println(stderr, "GetProcessHandleCount failed");
                return 1;
            }
            handles.push_back(n);
        }
    }
    const auto [cm, cp] = summarize(collection);
    std::println("collect {:.1f}/{:.1f} us (median/p95)", cm, cp);
    std::println("processes {}..{} handles start/mid/end {}/{}/{} range {}..{}", std::ranges::min(processes),
                 std::ranges::max(processes), handles.front(), handles[100], handles.back(), std::ranges::min(handles),
                 std::ranges::max(handles));
    // Keep the extra copy and thread walk out of the timed stage.
    static std::vector<std::byte> records;
    static ULONG capacity;
    static unsigned attempts;
    auto* const ntdll = GetModuleHandleW(L"ntdll.dll");
    static const auto query = ntdll ? collection_detail::resolve_query(ntdll) : nullptr;
    if (!query)
    {
        std::println(stderr, "Missing native query");
        return 1;
    }
    for (int i = 0; i < 2; ++i)
    {
        attempts = 0;
        const auto result =
            collection_detail::collect_processes({.resolve = [](HMODULE) -> collection_detail::native_query {
                return [](SYSTEM_INFORMATION_CLASS type, PVOID buffer, ULONG size, PULONG used) -> NTSTATUS {
                    ++attempts;
                    const auto status = query(type, buffer, size, used);
                    if (status == 0 && *used <= size)
                    {
                        capacity = size;
                        records.resize(*used);
                        std::memcpy(records.data(), buffer, *used);
                    }
                    return status;
                };
            }});
        if (!result || result->cause)
        {
            std::println(stderr, "Diagnostic capture failed");
            return 1;
        }
        // The collector validated all offsets. Never dereference copied name pointers.
        std::size_t threads = 0;
        std::size_t offset = 0;
        for (;;)
        {
            SYSTEM_PROCESS_INFORMATION record{};
            std::memcpy(&record, records.data() + offset, sizeof(record));
            threads += record.NumberOfThreads;
            if (!record.NextEntryOffset)
            {
                break;
            }
            offset += record.NextEntryOffset;
        }
        std::println("processes {} threads {} capacity {} used {} retries {}", result->rows.size(), threads, capacity,
                     records.size(), attempts - 1);
    }
}
