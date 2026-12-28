# Windows process memory in one snapshot

Working set answers how much pageable memory is resident for this process now.
Private bytes answer how much private memory Windows has committed to it.
The same private page can contribute to both. Adding them counts it twice.
[Working set][ws] and [process counters][ex] define these two measures.

## Reading a process row

All sizes below are **bytes per process**. Microsoft's [counter crosswalk][names]
maps performance counters to PSAPI fields. The [SDK header][sdk] confirms the
field layout. The [EX][ex] and [EX2][ex2] references define the values.

| Measure | PSAPI field | Interpretation |
| --- | --- | --- |
| Working Set | `WorkingSetSize` | Current private and shareable resident pages. [AWE and large pages][ws] fall outside this pageable set. |
| Working Set - Private | `PrivateWorkingSetSize` (EX2) | [Nonshareable portion][private] of the current working set. |
| Private Bytes / Commit Size | `PrivateUsage` | Current private commit, including committed pages outside the working set. |
| Shared commit | `SharedCommitUsage` (EX2) | Current shared commit. [EX2][ex2] gives no rule for dividing it among processes or inferring resident bytes. |
| Working Set Peak | `PeakWorkingSetSize` | Process high-water mark for the whole working set, including shareable pages. |
| Page File Bytes Peak | `PeakPagefileUsage` | Highest private commit over the process lifetime. |

[Page File Bytes][names] maps to `PagefileUsage`, another name for private
commit. It measures no disk occupancy. Prefer `PrivateUsage` because
[EX][ex] documents a zero `PagefileUsage` on Windows 7 and Server 2008 R2
and earlier. The crosswalk's historical Task Manager labels do not establish
what a generic **Memory** column means today. [EX2][ex2] lists updated
Windows 10 and 11 22H2 clients from September 2023 as its minimum.

## What changes the numbers?

- **Sharing.** One 4 KiB page in two [working sets][ws] contributes 8 KiB
  across the rows. Total minus private working set describes the shareable
  portion. [`Shared`][block] indicates eligibility, even with one user.
  `ShareCount` counts processes but tops out at seven. A [copy-on-write][cow]
  modification creates a private page even when the region still reports
  `MEM_IMAGE` or `MEM_MAPPED`.
- **Commit and paging.** [Committing fresh private pages][system] charges
  commit before first touch. [Trimming][ws] can lower the working set while
  private commit stays put. A page may still be cached in RAM or later move
  to disk. Neither the drop nor the difference between counters measures
  bytes paged out.
- **Release.** For ordinary private allocations, [decommit][free] removes the
  charge but retains the address reservation. Release also frees the address
  range. A page already outside the working set can therefore lower private
  bytes without lowering the working set. Earlier peaks remain and may have
  occurred at different times. Summing peaks cannot establish simultaneous use.

For machine-wide commit use [`PERFORMANCE_INFORMATION`][system]. Multiply
each count by `PageSize` to convert pages to bytes. `CommitTotal` counts
currently committed pages. `CommitLimit` gives the current ceiling before
paging file growth. `CommitPeak` records the most pages committed at once
since reboot. Process rows alone cannot establish those totals.

[ws]: https://learn.microsoft.com/en-us/windows/win32/memory/working-set
[ex]: https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex
[ex2]: https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex2
[names]: https://learn.microsoft.com/en-us/windows/win32/memory/memory-performance-information
[sdk]: https://github.com/microsoft/win32metadata/blob/0a23c13af1db90043d98f5824f42802332ff113e/generation/WinSDK/RecompiledIdlHeaders/um/Psapi.h#L501-L516
[private]: https://learn.microsoft.com/en-us/archive/msdn-magazine/2009/october/profiling-the-net-garbage-collected-heap
[block]: https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-psapi_working_set_block
[cow]: https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualquery
[system]: https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-performance_information
[free]: https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualfree
