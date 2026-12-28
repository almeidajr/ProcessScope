#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <print>
#include <psapi.h>
#include <set>
#include <stdexcept>
#include <string>
#include <tlhelp32.h>
#include <vector>
#include <wil/resource.h>

#include <winternl.h>

static_assert(sizeof(void*) == 8);
void check(bool ok, const char* operation)
{
    if (!ok)
    {
        auto code = GetLastError();
        std::println(stderr, "{} failed (last error {})", operation, code);
        throw std::runtime_error("probe failed");
    }
}
struct counters
{
    SIZE_T ws, commit;
    bool operator==(const counters&) const = default;
};
struct row
{
    DWORD pid;
    std::string name;
    DWORD threads;
    ULONG session;
    counters bytes;
};
using rows = std::vector<row>;
auto utf8(const wchar_t* text, int count) -> std::string
{
    if (!count)
        return {};
    char out[MAX_PATH * 3]{};
    int n = WideCharToMultiByte(CP_UTF8, 0, text, count, out, sizeof(out), nullptr, nullptr);
    check(n != 0, "WideCharToMultiByte");
    return {out, static_cast<size_t>(count == -1 ? n - 1 : n)};
}
// Mirror src/command.cpp through enumeration, skipping table construction and output.
auto baseline() -> rows
{
    wil::unique_tool_help_snapshot snap{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
    check(!!snap, "CreateToolhelp32Snapshot");
    PROCESSENTRY32W e{};
    e.dwSize = sizeof(e);
    check(Process32FirstW(snap.get(), &e) != 0, "Process32FirstW");
    rows result;
    do
    {
        result.push_back({e.th32ProcessID, utf8(e.szExeFile, -1), e.cntThreads, 0, {}});
    } while (Process32NextW(snap.get(), &e));
    check(GetLastError() == ERROR_NO_MORE_FILES, "Process32NextW");
    return result;
}

struct stats
{
    ULONG attempts{}, hint{}, capacity{}, used{};
};
auto capture(stats& s) -> rows
{
    auto query = reinterpret_cast<decltype(&NtQuerySystemInformation)>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation"));
    check(query != nullptr, "GetProcAddress");
    s = {0, 0, 65536, 0};
    std::vector<std::byte> buf;
    for (;;)
    {
        check(++s.attempts <= 8 && s.capacity <= 64 * 1024 * 1024, "growth limit");
        buf.resize(s.capacity);
        auto status = query(SystemProcessInformation, buf.data(), s.capacity, &s.used);
        if (status == 0)
            break;
        if (static_cast<ULONG>(status) != 0xc0000004UL)
        {
            std::println(stderr, "NTSTATUS {:x}", static_cast<ULONG>(status));
            throw std::runtime_error("probe failed");
        }
        check(s.used <= 64 * 1024 * 1024, "hint limit");
        s.hint = s.used;
        s.capacity = std::max(s.capacity * 2, s.used + 65536);
    }
    check(s.used <= s.capacity, "length");
    rows result;
    for (ULONG pos = 0;;)
    {
        SYSTEM_PROCESS_INFORMATION record{};
        check(s.used - pos >= sizeof(record), "header");
        std::memcpy(&record, buf.data() + pos, sizeof(record));
        auto step = record.NextEntryOffset;
        auto length = step ? step : s.used - pos;
        check(length <= s.used - pos && length >= sizeof(record) && step % 8 == 0, "offset");
        auto name = record.ImageName;
        auto first = reinterpret_cast<uintptr_t>(buf.data() + pos);
        auto ptr = reinterpret_cast<uintptr_t>(name.Buffer);
        check(!name.Length ||
                  (name.Length % 2 == 0 && name.Length <= name.MaximumLength && ptr % 2 == 0 &&
                   ptr >= first + sizeof(record) && ptr <= first + length - name.Length && name.Length <= length),
              "name bounds");
        result.push_back({HandleToULong(record.UniqueProcessId),
                          utf8(name.Buffer, name.Length / 2),
                          record.NumberOfThreads,
                          record.SessionId,
                          {record.WorkingSetSize, record.PrivatePageCount}});
        if (!step)
            return result;
        pos += step;
    }
}
auto find(const rows& data, DWORD pid) -> const row*
{
    auto it = std::ranges::find(data, pid, &row::pid);
    return it == data.end() ? nullptr : &*it;
}
auto psapi(HANDLE process) -> counters
{
    PROCESS_MEMORY_COUNTERS_EX m{};
    check(GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m)) != 0,
          "GetProcessMemoryInfo");
    return {m.WorkingSetSize, m.PrivateUsage};
}
void membership()
{
    stats s;
    auto a = baseline();
    auto b = capture(s);
    auto c = baseline();
    auto self = find(b, GetCurrentProcessId());
    check(self != nullptr, "self");
    int both = 0;
    int other = 0, matched = 0, other_match = 0, failed_match = 0, unstable = 0, missing = 0;
    std::map<DWORD, int> errors;
    for (auto& x : b)
    {
        auto l = find(a, x.pid), r = find(c, x.pid);
        bool match = l && r && l->name == x.name && r->name == x.name;
        matched += match;
        unstable += !l || !r;
        other += x.session != self->session;
        other_match += match && x.session != self->session;
        wil::unique_handle proc{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, x.pid)};
        DWORD err = proc ? 0 : GetLastError();
        if (!proc)
        {
            ++errors[err];
            failed_match += match;
            both += err == 5 && x.bytes.ws && x.bytes.commit;
        }
        if (x.pid == 0 || x.pid == 4 || &x == self || (l && r && !match))
            std::println("pid {} name [{}] tool [{}] [{}] session {} open {} ws {} private {}", x.pid, x.name,
                         l ? l->name : "-", r ? r->name : "-", x.session, err, x.bytes.ws, x.bytes.commit);
    }
    for (auto& x : a)
        missing += find(c, x.pid) && !find(b, x.pid);
    std::println("tool/native/tool {} {} {} matched {} other {}/{} failed matched {} one/both absent {} missing {} "
                 "hint {} capacity {} used {} attempts {}",
                 a.size(), b.size(), c.size(), matched, other_match, other, failed_match, unstable, missing, s.hint,
                 s.capacity, s.used, s.attempts);
    std::println("denied with both nonzero {}", both);
    for (auto [err, n] : errors)
        std::println("OpenProcess {} x {}", err, n);
}
auto handles() -> DWORD
{
    DWORD n{};
    check(GetProcessHandleCount(GetCurrentProcess(), &n) != 0, "GetProcessHandleCount");
    return n;
}
void benchmark()
{
    stats s;
    std::vector<double> timings[2];
    std::vector<size_t> counts, threads, used;
    std::map<ULONG, int> attempts;
    auto before = handles();
    for (int i = 0; i < 200; i++)
    {
        for (int j = 0; j < 2; j++)
        {
            auto k = (i + j) % 2;
            auto start = std::chrono::steady_clock::now();
            auto data = k ? capture(s) : baseline();
            auto end = std::chrono::steady_clock::now();
            timings[k].push_back(std::chrono::duration<double, std::micro>(end - start).count());
            if (k)
            {
                counts.push_back(data.size());
                size_t sum = 0;
                for (auto& item : data)
                    sum += item.threads;
                threads.push_back(sum);
                used.push_back(s.used);
                ++attempts[s.attempts];
            }
        }
    }
    auto after = handles();
    for (auto& v : timings)
    {
        std::ranges::sort(v);
        std::println("us median {} p95 {}", (v[99] + v[100]) / 2, v[189]);
    }
    for (auto& v : {counts, threads, used})
        std::println("{}..{}", std::ranges::min(v), std::ranges::max(v));
    for (auto [n, times] : attempts)
        std::println("{} attempts x {}", n, times);
    std::println("handles {} -> {}", before, after);
}
void wait(HANDLE h)
{
    check(WaitForSingleObject(h, 10000) == WAIT_OBJECT_0, "wait");
}
auto event_handle(DWORD parent, wchar_t id) -> wil::unique_handle
{
    auto name = L"ProcessScopeProbe" + std::to_wstring(parent) + id;
    wil::unique_handle h{CreateEventW(nullptr, FALSE, FALSE, name.c_str())};
    check(!!h, "CreateEvent");
    return h;
}
auto child(DWORD parent) -> int
{
    auto ready = event_handle(parent, L'r'), go = event_handle(parent, L'g');
    auto pause = [&] {
        check(SetEvent(ready.get()) != 0, "ready");
        wait(go.get());
    };
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    constexpr size_t size = 32 * 1024 * 1024;
    pause();
    wil::unique_virtualalloc_ptr<unsigned char> pages{
        static_cast<unsigned char*>(VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))};
    check(!!pages, "VirtualAlloc");
    pause();
    for (size_t i = 0; i < size; i += info.dwPageSize)
        pages.get()[i] = 1;
    pause();
    return 0;
}
void children()
{
    auto parent = GetCurrentProcessId();
    auto ready = event_handle(parent, L'r'), go = event_handle(parent, L'g');
    wchar_t path[MAX_PATH]{};
    auto length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    check(length && length < MAX_PATH, "path");
    std::set<DWORD> ids;
    int repeats = 0, seen = 0, after = 0;
    stats s;
    for (int i = 0; i < 202; i++)
    {
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        auto command = L"native " + std::to_wstring(i < 2 ? parent : 0);
        check(CreateProcessW(path, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi) != 0,
              "CreateProcess");
        wil::unique_handle proc{pi.hProcess}, thread{pi.hThread};
        repeats += !ids.insert(pi.dwProcessId).second;
        if (i < 2)
        {
            for (int stage = 0; stage < 3; stage++)
            {
                wait(ready.get());
                int stable = 0, exact = 0;
                counters last{};
                for (int n = 0; n < 10; n++)
                {
                    auto start = psapi(proc.get());
                    auto data = capture(s);
                    auto end = psapi(proc.get());
                    auto item = find(data, pi.dwProcessId);
                    check(item && item->name == "native.exe", "child name");
                    last = item->bytes;
                    stable += start == end;
                    exact += start == end && last == start;
                }
                std::println("child {} stage {} stable {} exact {} ws {} private {}", i, stage, stable, exact, last.ws,
                             last.commit);
                check(stable > 0 && exact == stable, "PSAPI equality");
                check(SetEvent(go.get()) != 0, "go");
            }
        }
        else
        {
            auto data = capture(s);
            auto item = find(data, pi.dwProcessId);
            wait(proc.get());
            if (item)
            {
                check(item->name == "native.exe", "retained name");
                ++seen;
            }
        }
        wait(proc.get());
        DWORD code{};
        check(GetExitCodeProcess(proc.get(), &code) && !code, "child status");
        proc.reset();
        thread.reset();
        if (i >= 2)
            after += find(capture(s), pi.dwProcessId) != nullptr;
        if (i == 1 || i == 101 || i == 201)
            std::println("handles after {} launches {}", i + 1, handles());
    }
    std::println("rapid seen {}/200 post-exit present {} repeated ids {}/202", seen, after, repeats);
}
auto wmain(int argc, wchar_t** argv) -> int
try
{
    if (argc > 1)
    {
        auto parent = std::stoul(argv[1]);
        return parent ? child(parent) : 0;
    }
    membership();
    benchmark();
    auto before = handles();
    children();
    std::println("children handles {} -> {}", before, handles());
    return 0;
}

catch (const std::exception& e)
{
    std::println(stderr, "{}", e.what());
    return 1;
}
