#include "collection.h"
#include "collection_detail.h"
#include "table.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <print>
#include <string_view>
#include <utility>
#include <variant>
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
    std::vector<double> rendering;
    std::vector<std::size_t> processes;
    std::vector<DWORD> handles;
    for (int i = -10; i < 200; ++i)
    {
        const auto start = clock::now();
        auto result = collect_processes();
        const auto collected = clock::now();
        auto* measured = result ? std::get_if<measured_snapshot>(&*result) : nullptr;
        if (!measured)
        {
            std::println(stderr, "Native capture failed");
            return 1;
        }
        const auto count = measured->rows.size();
        const auto render = clock::now();
        const auto table = process_table(std::move(measured->rows));
        const auto rendered = clock::now();
        assert(std::ranges::count(table, '\n') == static_cast<std::ptrdiff_t>(count + 1));
        if (i >= 0)
        {
            collection.push_back(us(collected - start).count());
            rendering.push_back(us(rendered - render).count());
            processes.push_back(count);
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
    const auto [rm, rp] = summarize(rendering);
    std::println("collect {:.1f}/{:.1f} render {:.1f}/{:.1f} us (median/p95)", cm, cp, rm, rp);
    std::println("processes {}..{} handles start/mid/end {}/{}/{} range {}..{}", std::ranges::min(processes),
                 std::ranges::max(processes), handles.front(), handles[100], handles.back(), std::ranges::min(handles),
                 std::ranges::max(handles));
    // Keep the extra copy and thread walk out of both timed stages.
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
        auto* measured = result ? std::get_if<measured_snapshot>(&*result) : nullptr;
        if (!measured)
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
        std::println("processes {} threads {} capacity {} used {} retries {}", measured->rows.size(), threads, capacity,
                     records.size(), attempts - 1);
    }
}
