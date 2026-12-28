# Memory collection on Windows x64

For [Research Windows process collection strategies](https://github.com/almeidajr/ProcessScope/issues/28), keep Tool Help for membership and use PSAPI for best-effort memory **if a later sample by PID is acceptable**. If every displayed value must provably belong to the captured process, this pairing falls short.

## What Windows supplies

- **Tool Help.** [One process-only snapshot][0] includes system-wide membership. [First][1] and [Next][2] supply a reusable [entry][3] with PID and executable name but no memory or creation time. Preserve [the collection contract](https://github.com/almeidajr/ProcessScope/issues/16#issuecomment-8127327826). Copy each name. Only a failed Next with `ERROR_NO_MORE_FILES` completes the walk. Capture or walk failure discards the table and reports the operation and immediate Windows error.
- **PSAPI for memory.** On modern Windows, [OpenProcess][6] with `PROCESS_QUERY_LIMITED_INFORMATION` and inheritance disabled suffices for [GetProcessMemoryInfo][4]. No debug privilege or VM read request is necessary for this API contract. Access still depends on the target. Microsoft documents invalid parameter for PID 0 and access denied for System and CSRSS. One successful [extended counters][9] query supplies current working set and private commit in bytes. The [limited-rights path](https://learn.microsoft.com/en-us/windows/win32/procthread/process-security-and-access-rights) applies from Vista onward. Windows 7 and later expose the K32 entry point with PSAPI version 2.
- **PSAPI for membership.** [EnumProcesses][5] returns IDs alone. Grow and retry when returned bytes equal capacity because truncation has no separate signal. Use only the final complete list. A failed call returns zero and sets a Windows error. [QueryFullProcessImageNameW][10] on the same limited handle as memory can supply a path, but denied opens lose even the name. That weakens [existing output guarantees](https://github.com/almeidajr/ProcessScope/issues/13).
- **Native alternative.** [NtQuerySystemInformation][8] with `SystemProcessInformation` returns PID, image name and memory fields together, avoiding a later PID join. Budget for process and thread data, resize using `ReturnLength` on insufficient space, validate offsets and string bounds, and handle failures as `NTSTATUS`. The caller owns the buffer. No per-row handle is needed. Microsoft recommends dynamic lookup and warns of incompatible changes. The reference labels peak working set in KB and describes `PrivatePageCount` in pages. Do not assume PSAPI byte semantics, complete standard-user visibility or atomic sampling. The lighter `SystemBasicProcessInformation` (Windows 11 build 26100.4770 onward) offers a reuse sequence number but its published layout lacks memory counters.

## Proposed failure and timing policy

Finish enumeration before enrichment. Own the [snapshot][0] (`INVALID_HANDLE_VALUE` on failure) with `wil::unique_tool_help_snapshot` and each [process][6] (null on failure) with `wil::unique_handle`. Both [WIL types](https://github.com/microsoft/wil/blob/8bab4b25e77415ee737d2f3cd547c989c73bd920/include/wil/resource.h#L2744-L2775) close their handles. Query once per successful open and release before the next row. On either failure, capture the operation and [last error](https://learn.microsoft.com/en-us/windows/win32/api/errhandlingapi/nf-errhandlingapi-getlasterror) immediately. Keep the row with unavailable memory. Preserve successful zero values.

[PID uniqueness ends at termination][7]. A process may exit before open, or a replacement may open successfully under that PID. Even an identical name cannot prove identity. [Creation time][11] from the opened handle alone lacks a captured counterpart. After open the handle stays bound through exit, but [query success][4] after exit is unspecified. Treat each success as a sample at query time. Avoid attributing every failure to exit or presenting a simultaneous system total.

## Cost model and verification

For N rows and H successful opens, count one [capture][0], one [First][1], N [Next][2] calls including exhaustion, one snapshot close, N [opens][6], H [memory queries][4] and H process closes. [PSAPI enumeration][5] replaces the walk with one or more list calls plus up to H initial [name queries][10]. [Native enumeration][8] takes one or more bulk calls plus buffer traversal. These are API counts, not measured latency or kernel transitions.

Measure release x64 as a standard user against the existing capture. Record OS build, row and thread counts, median and p95 collection time excluding output, first-to-last query span, errors by operation and code, and handle counts after repeated runs. Exercise other sessions, inaccessible targets, rapid exits and same-name replacements. Check native units and coverage against stable accessible processes before considering that route. Experiments can expose misattribution but cannot establish an identity guarantee.

[0]: https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-createtoolhelp32snapshot
[1]: https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-process32firstw
[2]: https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-process32nextw
[3]: https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/ns-tlhelp32-processentry32w
[4]: https://learn.microsoft.com/en-us/windows/win32/api/psapi/nf-psapi-getprocessmemoryinfo
[5]: https://learn.microsoft.com/en-us/windows/win32/api/psapi/nf-psapi-enumprocesses
[6]: https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-openprocess
[7]: https://learn.microsoft.com/en-us/windows/win32/procthread/process-handles-and-identifiers
[8]: https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntquerysysteminformation
[9]: https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex
[10]: https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-queryfullprocessimagenamew
[11]: https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesstimes
