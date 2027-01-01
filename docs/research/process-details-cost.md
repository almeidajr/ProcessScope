# When to collect Process Details

For [#211](https://github.com/almeidajr/ProcessScope/issues/211), keep the table's measurements live and request extra information only when someone opens details for a **Process Instance**. Show when each group was sampled. An on-demand priority class, for example, can change before the next **Process Snapshot**.

## What one capture buys

- The [row](../../src/snapshot.h) already carries executable name, PID and, when available, creation time, **Working Set** and **Private Bytes**. Use the [engine's](../../src/monitoring.cpp) **CPU Usage**, including missing values. Cumulative user and kernel times are also available on some rows. Estimate uptime at observation by subtracting creation time from [completion time](../../src/monitoring.h). Suppress missing or negative results and freeze the estimate with the snapshot. Wall-clock changes and exit during capture can affect it.
- The [collector](../../src/collection.cpp) already receives [SystemProcessInformation](https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntquerysysteminformation). Retaining thread count, handle count, session ID and parent PID adds storage and copying for each row but no extra Windows query. Microsoft describes these fields, warns the interface can change and recommends GetProcessHandleCount for handle count. Check the target SDK layout before relying on the parent field. Base priority describes threads. Use GetPriorityClass for the process class.
- The [Tool Help fallback](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/ns-tlhelp32-processentry32w) also contains thread count and parent PID. Today the collector keeps only name and PID there. A [parent PID can be reused](https://learn.microsoft.com/en-us/windows/win32/cimwin32prov/win32-process#properties). Display the recorded number alone unless the parent's identity can be established. A newer process with that PID cannot be the original parent.

## One request for one Process Identity

On a separate worker, open the PID with limited query access and compare [GetProcessTimes](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesstimes) creation ticks with the captured value. The [current parser](../../src/collection.cpp) reads creation time from reserved bytes. Verify agreement on supported builds. With missing or mismatched identity or denied access, keep the snapshot values and explain unavailable lookups. Never promote the [table's PID and name fallback](../adr/0002-keep-the-monitoring-view-one-module-that-returns-utf-8.md) to proof of identity.

Reuse the [same handle](https://learn.microsoft.com/en-us/windows/win32/procthread/process-handles-and-identifiers) for [path](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-queryfullprocessimagenamew), [architecture](https://learn.microsoft.com/en-us/windows/win32/api/wow64apiset/nf-wow64apiset-iswow64process2) and [priority class](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getpriorityclass). Open [one token](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-openprocesstoken) for [user SID, integrity level and elevation](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ne-winnt-token_information_class). Return independent results before attempting [account name resolution](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-lookupaccountsidw), which may contact trusted domains and time out. Release handles promptly.

[Win32_Process](https://learn.microsoft.com/en-us/windows/win32/cimwin32prov/win32-process) offers a command line through WMI. This separate query needs its own PID and creation date check in the returned record. Defer it if timestamp precision prevents reliable matching. [Enumeration can block indefinitely](https://learn.microsoft.com/en-us/windows/win32/api/wbemcli/nf-wbemcli-ienumwbemclassobject-next) with WBEM_INFINITE. A finite wait bounds only that call.

Keep at most the newest pending request. Discard late results after close, replacement or departure by checking both request and **Process Identity**. Ignoring results does not interrupt blocked calls. Defer potentially blocking fields until shutdown can remain responsive.

## Work per minute

At the [GUI intervals](../../src/monitoring_view.h), these are nominal attempts for one extra operation. The example assumes 320 processes. The [scheduler](../../src/monitoring.cpp) skips missed starts after overruns.

| Interval | Every row every capture | One row every capture | On demand |
| --- | ---: | ---: | ---: |
| 0.5 s | 38,400 | 120 | Once per open |
| 1 s | 19,200 | 60 | Once per open |
| 2 s | 9,600 | 30 | Once per open |
| 5 s | 3,840 | 12 | Once per open |

The [existing GUI measurements](gui-final-checks.md#measurements) with 312–338 processes recorded 0.1622% processor use by process times at 0.5 s and 0.0825% at 1 s. These baseline figures cannot predict added latency. No new timings were measured. Before adopting additional collection, compare capture overruns, CPU, memory, handles, UI response and close time with [the existing probe](overhead.md) and exercise rapid selection, exit, denied access and offline domain lookup separately.
