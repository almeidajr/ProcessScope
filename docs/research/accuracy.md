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
cl /nologo /O2 /MD /EHsc /std:c++23 /W4 /WX /permissive- /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /Isrc /Iout/build/x64-release/vcpkg_installed/x64-windows/include docs/research/accuracy.cpp out/build/x64-release/snapshot.lib advapi32.lib mincore.lib /Foout/accuracy.obj /Feout/accuracy.exe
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

## Results at f27c19f

Windows x64 26H2 build 26300.10253, Ryzen 7 7800X3D, 16 logical processors, Release, medium integrity, Administrators deny-only. Other work on the machine was not controlled.

The accuracy run passed with no discrepancies.

| Child | Captures | Timing mismatches | Stable pairs | Memory mismatches | User s | Kernel s | Working Set | Private Bytes | Median CPU Usage |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Sleeping | 200 | 0 | 200 | 0 | 0.000 | 0.000 | 13,905,920 | 9,318,400 | 0.000% |
| One thread | 200 | 0 | 200 | 0 | 19.797 | 0.031 | 22,302,720 | 17,739,776 | 6.231% |
| Four threads | 200 | 0 | 200 | 0 | 79.172 | 0.172 | 30,859,264 | 26,255,360 | 24.908% |
| Kernel | 200 | 0 | 200 | 0 | 0.531 | 19.297 | 39,096,320 | 34,553,856 | 6.229% |

All 10 arrivals and 10 departures appeared in the expected observation. The engine agreed with every recomputed CPU Usage value.

### 101% limit

**The 10-minute run is pending.** A 10-second trial (`saturate 10`) failed the 99.9% requirement:

| Interval | Valid | Mean | Min | p50 | p95 | p99 | Max | Above 101% |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 100 ms | 100 | 97.92% | 82.51% | 96.00% | 109.17% | 110.85% | 113.33% | 32 (32.0%) |
| 500 ms | 19 | 97.81% | 94.42% | 98.22% | 99.96% | 99.96% | 99.96% | 0 |
| 1,000 ms | 9 | 97.64% | 95.22% | 97.61% | 98.88% | 98.88% | 98.88% | 0 |

Earlier trials of the same length also put 0 to 2 of the 19 samples at 500 ms above 101%.

The only invalid sample at each interval was the first, which has no baseline. The engine agreed with every recomputed value.

The cause is the resolution of the Windows counters. Every difference was a whole number of 15.625 ms clock ticks. An interval can contain one tick more than its length accounts for on each processor, which adds up to 15.6 percentage points at 100 ms, 3.1 at 500 ms and 1.6 at 1,000 ms. No sample exceeded 100% by more than that. The measurements are therefore consistent with correct counters and a limit that is tighter than their resolution.

Other Windows builds, more than one processor group, protected processes and real PID reuse remain untested.
