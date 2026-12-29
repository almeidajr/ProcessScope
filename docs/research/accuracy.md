# Verify monitoring accuracy on Windows x64

Run these manual checks before the first monitoring release and after changes to collection or CPU Usage. Keep them outside CI. The [probe](accuracy.cpp) runs the shipping [monitoring engine](../../src/monitoring.h) and collector against child processes that it starts. It needs a standard user, refuses to run elevated and exits nonzero when a requirement fails. [Investigate](https://github.com/almeidajr/ProcessScope/issues/69) unexplained discrepancies before shipping.

## Run

Use an unelevated x64 Developer PowerShell from the repository root with the [build prerequisites](../../README.md#build-and-run).

```powershell
git rev-parse HEAD
Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' | Select-Object CurrentBuild, UBR, DisplayVersion
(Get-CimInstance Win32_Processor).Name
whoami /groups
cmake --preset x64-release && cmake --build --preset x64-release --target snapshot
cl /nologo /O2 /MD /EHsc /std:c++23 /W4 /WX /permissive- /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /Isrc /Iout/build/x64-release/vcpkg_installed/x64-windows/include docs/research/accuracy.cpp out/build/x64-release/snapshot.lib advapi32.lib /Foout/accuracy.obj /Feout/accuracy.exe
./out/accuracy.exe
./out/accuracy.exe saturate 600
```

The first run takes about 20 seconds. Pause other work before the second, which uses every logical processor for 10 minutes. The output has no process names other than the probe's roles. A job object ends the children if the probe stops early.

## Method

**Counters and memory.** The engine makes 200 observations at 100 ms of four children: sleeping, one busy thread, four busy threads, and one thread repeating file metadata queries. Each child touches a different amount of memory. The capture function reads `GetProcessTimes` and `GetProcessMemoryInfo` on the original child handles immediately before and after calling `collect_processes()`. Require:

- the exact creation time, and user and kernel counters within their inclusive bounds, in every capture
- exact Working Set and Private Bytes whenever both reference readings agree, and at least one such stable pair per child
- counters that show each child did its kind of work

**Process changes.** Ten times during that run the probe starts a process between two captures and later ends it. Require exactly one Process Arrival with the right creation time and one Process Departure, each in the next observation, and no changes for the four children.

**101% limit.** One child runs a busy thread per logical processor. Three independent engines observe it at 100, 500 and 1,000 ms during the same period, so 10 minutes cover all three intervals. Their captures coincide at every full second. The engine delivers only capped or unavailable values, so the probe recomputes the uncapped value from the counters in consecutive observations, the engine's elapsed time and its processor count. It requires the engine's result to agree with every recomputed value, mean usage of at least 95% to show saturation, and at most 0.1% of valid samples above 101%. A scripted run checks the same comparison on both sides of the limit first.

## Results at 6ed64c9

Windows x64 26H2 build 26300.10253, Ryzen 7 7800X3D, 16 logical processors, Release, medium integrity, Administrators deny-only. Other work on the machine was not controlled.

The accuracy run passed with no discrepancies.

| Child | Captures | Timing mismatches | Stable pairs | Memory mismatches | User s | Kernel s | Working Set | Private Bytes | Median CPU Usage |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Sleeping | 200 | 0 | 200 | 0 | 0.000 | 0.000 | 13,897,728 | 9,310,208 | 0.000% |
| One thread | 200 | 0 | 200 | 0 | 19.797 | 0.062 | 22,282,240 | 17,707,008 | 6.237% |
| Four threads | 200 | 0 | 200 | 0 | 79.219 | 0.156 | 30,859,264 | 26,259,456 | 24.941% |
| Kernel | 200 | 0 | 200 | 0 | 0.594 | 19.281 | 39,084,032 | 34,529,280 | 6.236% |

All 10 arrivals and 10 departures appeared in the expected observation. The engine agreed with every recomputed CPU Usage value.

### 101% limit

**The 10-minute run is pending.** A 10-second trial (`saturate 10`) failed the 99.9% requirement:

| Interval | Valid | Mean | Min | p50 | p95 | p99 | Max | Above 101% |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 ms | 99 | 98.53% | 82.67% | 96.67% | 109.67% | 111.83% | 111.83% | 34 (34.3%) |
| 500 ms | 19 | 98.62% | 96.20% | 98.53% | 101.29% | 101.29% | 101.29% | 2 (10.5%) |
| 1,000 ms | 9 | 98.46% | 97.16% | 98.97% | 99.51% | 99.51% | 99.51% | 0 |

The only invalid sample at each interval was the first, which has no baseline. The engine agreed with every recomputed value.

The cause is the resolution of the Windows counters. Every difference was a whole number of 15.625 ms clock ticks. An interval can contain one tick more than its length accounts for on each processor, which adds up to 15.6 percentage points at 100 ms, 3.1 at 500 ms and 1.6 at 1,000 ms. No sample exceeded 100% by more than that. The measurements are therefore consistent with correct counters and a limit that is tighter than their resolution.

Other Windows builds, more than one processor group, protected processes and real PID reuse remain untested.
