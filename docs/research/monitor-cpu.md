# Windows per-process CPU usage

[Research #54](https://github.com/almeidajr/ProcessScope/issues/54) informs [the CPU definition in #56](https://github.com/almeidajr/ProcessScope/issues/56). One continuously busy thread on eight active logical processors represents **12.5% of machine time** or **100% of one processor**. Both conventions measure execution time. Utility and cycle shares answer different questions.

## Documented Windows measurements

- [GetProcessTimes](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesstimes) returns cumulative kernel and user durations summed across the process's threads, each in 100 ns units. Parallel execution can accumulate several seconds per elapsed second. The call requires query or limited-query access. A failed call supplies no usable measurement.
- [Performance Monitor's process time convention](https://learn.microsoft.com/en-us/windows/win32/perfctrs/collecting-performance-data) allows up to 100% per processor. Microsoft's two threads using 75% and 80% of separate processors give 155% combined, or 77.5% of a two-processor machine. The same documentation shows why matching successive instances by name and ordinal can cross process lifetimes.
- [Processor Utility](https://learn.microsoft.com/en-us/troubleshoot/windows-client/performance/cpu-usage-exceeds-100) accounts for performance relative to nominal speed. Boost can take it above 100% even for the machine. [QueryProcessCycleTime](https://learn.microsoft.com/en-us/windows/win32/api/realtimeapiset/nf-realtimeapiset-queryprocesscycletime) counts kernel and user cycles across threads. A process cycle count alone supplies neither elapsed seconds nor a system cycle denominator.

## Deriving a machine time share

For the same process lifetime at two observations, compute the following from the documented units above.

    cpu_seconds = (delta_kernel + delta_user) / 10,000,000
    elapsed_seconds = delta_QPC / QueryPerformanceFrequency
    machine_percent = 100 * cpu_seconds / (elapsed_seconds * N)

Use actual observation timestamps. A nominal one-second timer that fires after two seconds would double the result if used as the divisor. [QueryPerformanceCounter](https://learn.microsoft.com/en-us/windows/win32/sysinfo/acquiring-high-resolution-time-stamps) measures intervals independently of civil clock changes and includes sleep. A sample spanning standby will therefore dilute the average. Timestamping a whole collection approximates the interval for individual rows when reads are staggered.

For a stable machine, take N from [GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getactiveprocessorcount). This gives each logical processor equal weight, even if affinity limits a process to one. [Windows 11 and Server 2022](https://learn.microsoft.com/en-us/windows/win32/procthread/processor-groups) allow processes to span groups by default. An alternative denominator, the system kernel plus user delta from [GetSystemTimes](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getsystemtimes), already includes idle time in kernel time. Above 64 logical processors it covers only the calling thread's primary group. Pairing that with a machine-wide numerator can overstate the share.

## What other displays establish

- **Task Manager.** [Microsoft describes the Windows 8 shift to utility](https://learn.microsoft.com/en-us/troubleshoot/windows-client/performance/cpu-usage-exceeds-100) for overall CPU. [Windows 11 KB5064081, build 26100.5074](https://support.microsoft.com/en-us/servicing/os/windows-11/2025/08/august-29-2025-kb5064081-os-build-26100-5074-preview) announced consistent CPU reporting across pages. The optional Details column CPU Utility retains the earlier Processes value. The announcement leaves the exact per-process formula, sampling and rounding unspecified.
- **Sysinternals Process Explorer.** The [v15.05 release note](https://techcommunity.microsoft.com/blog/sysinternals-blog/updates-autoruns-v11-coreinfo-v3-01-procdump-v4-01-process-explorer-v15-05-and-m/725967) confirms cycle-based CPU accounting on Windows 7. It gives no current normalization formula or guarantee across builds.
- **System Informer, source observation.** In [this revision](https://github.com/winsiderss/systeminformer/blob/28da5cda5a5d819048fc6d9285feb7c5cd6d4376/SystemInformer/procprv.c#L3013-L3052), cycle mode divides the process cycle delta by the system cycle total for the interval. Time mode divides the kernel and user deltas by system time for the interval and adds the fractions. The [cycle denominator](https://github.com/winsiderss/systeminformer/blob/28da5cda5a5d819048fc6d9285feb7c5cd6d4376/SystemInformer/procprv.c#L2719-L2886) includes adjustments for new and exiting processes and system cycles. Summing only surviving visible rows can miss contributions.

## Suggested checks for #56

These are derived checks, with no live comparison performed. Require two successful readings of one lifetime, positive elapsed time, stable positive N and nondecreasing counters. Rebaseline after an invalid pair. Equal counters on a valid pair give zero. Round only for display.

Check one and two continuously busy threads over several aligned intervals on eight logical processors for approximately 12.5% and 25% machine time. Record OS build, tool version, page, column, mode, processor groups and refresh interval. Compare the same process lifetime, excluding grouped application totals. Verify arithmetic against captured deltas. Independently refreshed displays can sample different bursts and round differently, so exact row equality is a poor acceptance test.
