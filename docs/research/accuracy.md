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

**Process changes.** Ten times during that run the probe starts a process between two captures and later ends it. Require exactly one Process Arrival with the right creation time and one Process Departure, each in the next observation, and no other for that process. The probe compares each observation with the one before it.

**Limit.** The engine rejects a value only if it exceeds both 101% and the elapsed time plus one clock step of 15.625 ms on every processor. One child runs a busy thread per logical processor. Three independent engines observe it at 100, 500 and 1,000 ms during the same period, so 10 minutes cover all three intervals. Their captures coincide at every full second. The engine delivers only capped or unavailable values, so the probe recomputes the uncapped value from the counters in consecutive observations, the engine's elapsed time and its processor count. It requires the engine's result to agree with every recomputed value, mean usage of at least 95% to show saturation, and at most 0.1% of valid samples above the limit. A scripted run checks the same comparison on both sides of the limit first.

## Results at f27c19f

These are console results, from before version 0.2.0. The engine still marked process changes itself, and the console showed the values.

Windows x64 26H2 build 26300.10253, Ryzen 7 7800X3D, 16 logical processors, Release, medium integrity, Administrators deny-only. Other work on the machine was not controlled during the accuracy run.

The accuracy run passed with no discrepancies.

| Child | Captures | Timing mismatches | Stable pairs | Memory mismatches | User s | Kernel s | Working Set | Private Bytes | Median CPU Usage |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Sleeping | 200 | 0 | 200 | 0 | 0.000 | 0.000 | 13,905,920 | 9,318,400 | 0.000% |
| One thread | 200 | 0 | 200 | 0 | 19.797 | 0.031 | 22,302,720 | 17,739,776 | 6.231% |
| Four threads | 200 | 0 | 200 | 0 | 79.172 | 0.172 | 30,859,264 | 26,255,360 | 24.908% |
| Kernel | 200 | 0 | 200 | 0 | 0.531 | 19.297 | 39,096,320 | 34,553,856 | 6.229% |

All 10 arrivals and 10 departures appeared in the expected observation. The engine agreed with every recomputed CPU Usage value.

### CPU Usage limit

This run measured the first limit, 101% at every interval. Its results led to the current one, which also [allows one clock step per processor](https://github.com/almeidajr/ProcessScope/issues/69).

**With the current limit, a one-minute run (`saturate 60`) at 6c29c68 passed.** The limit rejected none of 599, 119 and 59 valid samples at 100, 500 and 1,000 ms. The highest values were 113.9096%, 101.2826% and 99.3280%, with mean usage of 98.0%. No sample of the 10-minute run below exceeded 100% by more than one clock step per processor either.

**It passed again at f432065,** after the comparison with the preceding snapshot moved into one class. The limit rejected none of 599, 119 and 59 valid samples, and the engine agreed with every recomputed value. The highest values were 116.2663%, 101.6683% and 100.3231%, with mean usage of 98.6%.

**The 10-minute run (`saturate 600`) met the 99.9% requirement only at 1,000 ms.** It exited 1. Builds were paused during the run, and the child used 98.1% of the machine on average.

| Uncapped CPU Usage | 100 ms | 500 ms | 1,000 ms |
| --- | ---: | ---: | ---: |
| Valid samples | 5,999 | 1,199 | 599 |
| Mean | 98.1333% | 98.1496% | 98.1484% |
| Minimum | 74.3414% | 90.3143% | 91.0284% |
| p0.1 | 78.1208% | 90.4447% | 91.0284% |
| p1 | 84.8341% | 92.3121% | 93.5169% |
| p50 | 96.9335% | 98.3018% | 98.3847% |
| p95 | 109.4535% | 100.6279% | 99.7086% |
| p99 | 111.6767% | 101.4451% | 100.1327% |
| p99.9 | 114.6105% | 101.8568% | 100.8005% |
| Maximum | 118.0826% | 102.1770% | 100.8005% |
| Above 100% | 2,108 | 159 | 9 |
| Above 101% | 1,862 (31.04%) | 27 (2.25%) | 0 |
| Smallest limit that 99.9% of this run's samples meet | 114.6105% | 101.8568% | 100.8005% |

Percentiles use the nearest rank, so the smallest limit equals p99.9. The only otherwise invalid sample at each interval was the first, which has no baseline. The engine agreed with every recomputed value.

**What a user sees.** The saturating process shows `N/A` in these observations, including the first:

| Interval | Observations with `N/A` | Rejected samples in a row |
| --- | ---: | --- |
| 100 ms | 1,863 of 6,000 (31.05%) | 1,596 single, 127 pairs, 4 triples |
| 500 ms | 28 of 1,200 (2.33%) | 27 single |
| 1,000 ms | 1 of 600 (0.17%) | none |

Rejected samples are mostly isolated, so a value usually returns in the next observation.

**Cause.** The data fit the resolution of the Windows counters. Every difference was a whole number of 15.625 ms clock ticks. An interval can contain one tick more on each processor than its length accounts for. That adds up to 15.6 percentage points over exactly 100 ms, 3.1 over 500 ms and 1.6 over 1,000 ms. The effect grows when a late capture shortens the next interval. The maximum of 118.0826% covered 65.3 ms, where one tick is worth up to 23.9 points. No sample exceeded 100% by more than one tick per processor over its actual elapsed time, so nothing in this run contradicts the explanation.

Other Windows builds, more than one processor group, protected processes and real PID reuse remain untested.
