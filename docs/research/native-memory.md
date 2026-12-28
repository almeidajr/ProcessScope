# Native process memory on Windows x64

[Measure native Windows process memory collection](https://github.com/almeidajr/ProcessScope/issues/38) tests the [Define process identity and snapshot consistency](https://github.com/almeidajr/ProcessScope/issues/31#issuecomment-8161468430). On this build, one native record supplied the PID, name and both byte values together. That avoids a later PID join. Two caveats affect adoption. PID 0 needs a display decision and the observed units differ from Microsoft's description of private pages.

## Reproduce

Use the [repository prerequisites](../../README.md#build-and-run) in a non-elevated x64 VS developer shell. Check the build and token locally. Keep the probe filename for its child-name check.

```powershell
Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' | Select-Object CurrentBuild, UBR, DisplayVersion
whoami /groups
whoami /priv
cmake --preset x64-release
cmake --build --preset x64-release
cl /nologo /O2 /MD /EHsc /std:c++23 /W4 /permissive- /DNOMINMAX /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /Iout/build/x64-release/vcpkg_installed/x64-windows/include docs/research/native.cpp /Foout/native.obj /Feout/native.exe
./out/native.exe
```

All observations below come from one [probe](native.cpp) run on Windows x64 26H2 build 26300.10253 with SDK 10.0.26100.0. The account ran with a filtered medium-integrity token, Administrators deny-only and no SeDebugPrivilege. No elevation. A separate non-admin account, other builds, architectures and other interactive users were untested.

## Byte comparison

Two successive children paused on events at each stage. Each of ten native captures per stage was bracketed by [GetProcessMemoryInfo](https://learn.microsoft.com/en-us/windows/win32/api/psapi/nf-psapi-getprocessmemoryinfo) calls on the original child handle. All 60 pairs had unchanged endpoints. Every raw native WorkingSetSize and PrivatePageCount pair equaled [PSAPI WorkingSetSize and PrivateUsage in bytes](https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex) exactly. Last sample per stage below.

| Stage | Child A working set | A private | Child B working set | B private |
|---|---:|---:|---:|---:|
| Waiting | 4,222,976 | 778,240 | 4,218,880 | 765,952 |
| Commit 32 MiB untouched | 4,222,976 | 34,398,208 | 4,218,880 | 34,385,920 |
| Write one byte per page | 37,777,408 | 34,398,208 | 37,773,312 | 34,385,920 |

[VirtualAlloc](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualalloc) separates commit from first access. Commit increased process private bytes by the request plus 65,536 bytes in both children, with no working set change. The extra charge is unexplained. Touch increased working set by exactly 33,554,432 bytes without changing private bytes.

## Coverage and races

A [Tool Help](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-createtoolhelp32snapshot) capture before and after native enumeration gave the same 338 PIDs in all three tables. 337 names matched exactly, including System (4) and the collector (session 1). Of 146 rows outside the collector's session, 145 matched. The only exception was PID 0, empty natively and `[System Process]` in both Tool Help walks. If preserving that label, explicitly synthesize it for empty PID 0 only.

After the walks, [OpenProcess](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-openprocess) with PROCESS_QUERY_LIMITED_INFORMATION returned error 87 for PID 0 and error 5 for 152 PIDs including System. All 152 had matching names and two nonzero native counters. Their accuracy could not be independently verified. These opens only classify access at a later time. Equal bracketing observations cannot rule out changes between calls.

Each of 200 additional same-name children exited immediately. A capture started after launch found 200/200, with owned names still readable after exit. A new capture after waiting and closing child handles found 0/200 of those PIDs. No repeated child PID across 202 launches. This leaves actual [PID reuse](https://learn.microsoft.com/en-us/windows/win32/procthread/process-handles-and-identifiers) untested. No claim of simultaneous sampling or a maximum row skew follows.

## Cost and cleanup

200 pairs after the membership check, alternating first source. Steady clock through return of owned rows including allocation, enumeration and UTF-8 conversion, excluding sorting, formatting, output, diagnostics, access probes and destruction of returned rows. Tool Help mirrors the [existing walk](../../src/command.cpp) with the same probe row type as native. Median averages the middle two and p95 uses nearest rank.

| Source | Median µs | p95 µs |
|---|---:|---:|
| Tool Help | 3066.6 | 3135.6 |
| Native | 1595.2 | 1663.9 |

Native returned 338 processes, 6,167–6,171 threads and 714,872–715,192 bytes. Every timed capture took two calls. The probe starts at 65,536 bytes. On NTSTATUS 0xC0000004 it retries with the larger of double capacity or ReturnLength plus 65,536, capped at eight attempts and 64 MiB. The coverage run requested 715,192, grew to 780,728 and used 715,192. Only the successful result is walked. No per-row native query span exists.

The vector releases the native buffer after copying names and counters. WIL owns snapshots, process, thread and event handles and virtual allocations. [Handle counts](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesshandlecount) were 50 before and after timing. The child harness reached 57 with two events open after 2, 102 and 202 launches, ending at 55. Five additional handles remained unexplained, with no progressive growth observed.

## Compatibility

[Microsoft's native reference](https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntquerysysteminformation) describes process records and thread data, warns of incompatible changes, describes PrivatePageCount in pages and leaves current WorkingSetSize without an explicit byte contract. The [.NET runtime](https://github.com/dotnet/runtime/blob/main/src/libraries/System.Diagnostics.Process/src/System/Diagnostics/ProcessManager.Windows.cs#L1087-L1091) uses both fields directly, which corroborates the observations without establishing a Windows guarantee. Scaling by page size would have broken every controlled comparison. Treat unscaled bytes as build-specific evidence. Dynamic lookup and bounds checks cannot detect a semantic change. Missing exports, malformed records, retry exhaustion and fallback were untested. Follow the identity decision on incompatibility and take one fresh Tool Help table with unavailable memory, discarding native results.
