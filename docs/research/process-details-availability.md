# Process details without elevation on Windows 11 x64

For [#210](https://github.com/almeidajr/ProcessScope/issues/210), reuse the selected
[**Process Snapshot** and **CPU Usage**](../../GLOSSARY.md) first. Request
`PROCESS_QUERY_LIMITED_INFORMATION` (Q below) for additional values. These
are documented requirements. Actual access depends on the target and caller.
This is a documentation review, with no coverage measurements.

## Which values can a standard user read?

| Candidate | Source and minimum access | Meaning and limits |
| --- | --- | --- |
| Executable name, PID, thread count | [Tool Help](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-createtoolhelp32snapshot) with `TH32CS_SNAPPROCESS`, no target handle | [PROCESSENTRY32W](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/ns-tlhelp32-processentry32w) gives `szExeFile`, `th32ProcessID` and `cntThreads` at capture. The name alone gives no path. |
| Parent process | Same [entry](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/ns-tlhelp32-processentry32w), `th32ParentProcessID` | Report the recorded PID. See identity limits below. |
| Executable path | [QueryFullProcessImageNameW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-queryfullprocessimagenamew), Q | Flag zero requests Win32 format. Grow the buffer if needed. Keep the name if this fails. |
| Creation time, uptime | [GetProcessTimes](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesstimes), Q | Preserve the full creation FILETIME for **Process Identity**. For a live sample subtract creation from capture time in UTC. This wall-clock estimate includes sleep and can jump after clock changes. Reject negative durations. |
| CPU Usage | [GetProcessTimes](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesstimes), Q for each sample | Reuse the [engine percentage](../../GLOSSARY.md) from consecutive observations with confirmed **Process Continuity**. One cumulative user and kernel time reading cannot supply it. |
| Working Set, Private Bytes | [GetProcessMemoryInfo](https://learn.microsoft.com/en-us/windows/win32/api/psapi/nf-psapi-getprocessmemoryinfo), Q | [PROCESS_MEMORY_COUNTERS_EX](https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex) gives resident bytes in `WorkingSetSize` and private committed bytes in `PrivateUsage`. Reuse the table sample. |
| Handle count | [GetProcessHandleCount](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesshandlecount), Q | Open handles held by this process at query time. |
| Priority class | [GetPriorityClass](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getpriorityclass), Q | Process scheduling class. A zero result means failure. The snapshot's base priority is a different quantity. |
| Architecture | [IsWow64Process2](https://learn.microsoft.com/en-us/windows/win32/api/wow64apiset/nf-wow64apiset-iswow64process2), Q | On success use the guest machine unless it is `IMAGE_FILE_MACHINE_UNKNOWN` (no WOW64), then use the native machine. On x64 expect [I386 for x86 and AMD64 for x64](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format). Preserve unexpected machine codes and distinguish query failure. |
| Session ID | [ProcessIdToSessionId](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-processidtosessionid), `PROCESS_QUERY_INFORMATION` | Windows session for the PID. [TokenSessionId](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ne-winnt-token_information_class) describes the token. [Win32_Process.SessionId](https://learn.microsoft.com/en-us/windows/win32/cimwin32prov/win32-process) is a provider alternative. |
| User account | Token access below, [TokenUser](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-token_user) | Resolve its SID via [LookupAccountSidW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-lookupaccountsidw). Domain lookups may time out. Keep the SID if unmapped. |
| Integrity level | Token access, [TokenIntegrityLevel](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-token_mandatory_label) | Mandatory label SID. Preserve unknown levels. |
| Elevation | Token access, [TokenElevation](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-token_elevation) | Nonzero `TokenIsElevated` means elevated. Query it independently of integrity. |
| Command line | [Win32_Process.CommandLine](https://learn.microsoft.com/en-us/windows/win32/cimwin32prov/win32-process), local WMI read | Optional provider text. See limitations below. |

**Token access** requires Q for [OpenProcessToken](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-openprocesstoken) and a separate
`TOKEN_QUERY` grant for [GetTokenInformation](https://learn.microsoft.com/en-us/windows/win32/api/securitybaseapi/nf-securitybaseapi-gettokeninformation). Read each
[information class](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ne-winnt-token_information_class) independently. A denied token leaves process
handle queries usable.

## Keep results tied to the selected Process Instance

- [OpenProcess](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-openprocess) checks the requested rights. PID zero gives invalid
  parameter. System and CSRSS can deny access. [Protected processes](https://learn.microsoft.com/en-us/windows/win32/procthread/process-security-and-access-rights)
  restrict full query and memory reads. Requesting extra rights up front
  can lose otherwise readable fields. Report denial separately from exit.
- Compare creation time on the opened handle with the selected PID and
  creation time before using it. If missing or mismatched, retain only
  results already tied to the row. The [table's PID and name fallback](../adr/0002-keep-the-monitoring-view-one-module-that-returns-utf-8.md)
  is insufficient for new queries. [Exit signals the process object](https://learn.microsoft.com/en-us/windows/win32/procthread/terminating-a-process).
  A [zero-time wait](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-waitforsingleobject) requires `SYNCHRONIZE`. Discard fresh PID-only
  lookups if exit during collection cannot be ruled out. Stop advancing
  uptime after the last known live sample.
- [Parent PIDs can be reused](https://learn.microsoft.com/en-us/windows/win32/cimwin32prov/win32-process). A newer candidate cannot be the original
  parent under normal clock ordering. An older timestamp alone supplies no
  recorded parent **Process Identity**. Avoid attaching a name from a PID
  match alone. Windows also [allows an explicit parent](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-updateprocthreadattribute) distinct from
  the caller that launched the child.

## Command line and version-sensitive behavior

[GetCommandLineW](https://learn.microsoft.com/en-us/windows/win32/api/processenv/nf-processenv-getcommandlinew) reads only the caller. WMI documents a command line
when applicable. Local reads need [WBEM_ENABLE](https://learn.microsoft.com/en-us/windows/win32/wmisdk/namespace-access-rights-constants)
in `root\cimv2`, subject to provider checks. No universal target handle
grant is promised. Check PID and CreationDate together, accounting for
[CIM microsecond precision](https://learn.microsoft.com/en-us/windows/win32/wmisdk/cim-datetime) versus FILETIME ticks. Reject ambiguous,
missing or stale results. Treat text as potentially sensitive and mutable
([Microsoft's explanation](https://devblogs.microsoft.com/oldnewthing/20090223-00/?p=19063)).
Keep it out of diagnostics.

Avoid relying on private command-line information classes, remote PEB
layouts or undocumented snapshot members. Microsoft warns that
[NtQueryInformationProcess](https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntqueryinformationprocess) and [NtQuerySystemInformation](https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntquerysysteminformation)
can change. A successful probe on one build would establish behavior only
for that configuration.
