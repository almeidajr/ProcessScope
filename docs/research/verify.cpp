#include "collection.h"
#include <Windows.h>

#include <algorithm>
#include <print>
#include <psapi.h>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <wil/resource.h>

namespace
{
void require(bool is_satisfied, const char* message)
{
    if (!is_satisfied)
    {
        throw std::runtime_error(message);
    }
}

using counts = std::pair<SIZE_T, SIZE_T>;
auto psapi(HANDLE process) -> counts
{
    PROCESS_MEMORY_COUNTERS_EX m{};
    require(GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m)) != 0,
            "GetProcessMemoryInfo");
    return {m.WorkingSetSize, m.PrivateUsage};
}

void sample(HANDLE process, DWORD pid, int stage)
{
    int stable = 0;
    for (int i = 0; i < 10; ++i)
    {
        const auto before = psapi(process);
        const auto result = collect_processes();
        const auto after = psapi(process);
        require(result && std::holds_alternative<measured_snapshot>(*result), "failed capture or fallback");
        const auto& rows = std::get<measured_snapshot>(*result).rows;
        const auto it = std::ranges::find_if(rows, [pid](const auto& row) { return row.info.pid == pid; });
        require(it != rows.end() && it->info.executable == "prova-雪.exe", "child missing or renamed");
        const counts actual{it->memory.working_set, it->memory.private_bytes};
        std::println("{} {} {} {} {} {} {} {} {}", pid, stage, i, before.first, before.second, actual.first,
                     actual.second, after.first, after.second);
        if (before == after)
        {
            require(actual == before, "stable PSAPI mismatch");
            ++stable;
        }
    }
    require(stable > 0, "no stable sample");
}

void wait(HANDLE h)
{
    require(WaitForSingleObject(h, 30000) == WAIT_OBJECT_0, "wait");
}

auto event_handle(DWORD parent, wchar_t id) -> wil::unique_handle
{
    auto name = L"ProcessScopeProbe" + std::to_wstring(parent) + id;
    wil::unique_handle h{CreateEventW(nullptr, FALSE, FALSE, name.c_str())};
    require(!!h, "CreateEvent");
    return h;
}

auto child(DWORD parent) -> int
{
    auto ready = event_handle(parent, L'r');
    auto go = event_handle(parent, L'g');
    auto pause = [&] {
        require(SetEvent(ready.get()) != 0, "ready");
        wait(go.get());
    };
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    constexpr size_t size = 32 * 1024 * 1024;
    pause();
    wil::unique_virtualalloc_ptr<unsigned char> pages{
        static_cast<unsigned char*>(VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))};
    require(!!pages, "VirtualAlloc");
    pause();
    for (size_t i = 0; i < size; i += info.dwPageSize)
        pages.get()[i] = 1;
    pause();
    return 0;
}
} // namespace

int main(int argc, char** argv)
try
{
    if (argc == 2)
    {
        return child(std::stoul(argv[1]));
    }
    const auto parent = GetCurrentProcessId();
    auto ready = event_handle(parent, L'r');
    auto go = event_handle(parent, L'g');
    std::println("pid stage sample before_ws before_private captured_ws captured_private after_ws after_private");
    for (int i = 0; i < 2; ++i)
    {
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION info{};
        auto command = L"child " + std::to_wstring(parent);
        require(CreateProcessW(L"out\\prova-雪.exe", command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                               &startup, &info) != 0,
                "CreateProcess");
        wil::unique_handle process{info.hProcess};
        wil::unique_handle thread{info.hThread};
        for (int stage = 0; stage < 3; ++stage)
        {
            wait(ready.get());
            sample(process.get(), info.dwProcessId, stage);
            require(SetEvent(go.get()) != 0, "go");
        }
        wait(process.get());
        DWORD code{};
        require(GetExitCodeProcess(process.get(), &code) && code == 0, "child failed");
    }
    return 0;
}
catch (const std::exception& e)
{
    std::println(stderr, "{}", e.what());
    return 1;
}
