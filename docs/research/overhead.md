# Measure monitoring overhead, latency and long runs on Windows x64

Run these manual checks before the first monitoring release and after changes to collection, the engine, its clock, its schedule or the worker. Keep them outside CI. The [probe](overhead.cpp) runs the shipping [monitoring engine](../../src/monitoring.h), [worker](../../src/monitoring_worker.h) and collector. Its `gui-` modes measure the real window program from outside. It needs a standard user, refuses to run elevated and exits nonzero when a requirement fails. [Investigate](https://github.com/almeidajr/ProcessScope/issues/69) every missed target before shipping.

## Run

Use an unelevated x64 Developer PowerShell from the repository root with the [build prerequisites](../../README.md#build-and-run).

```powershell
git rev-parse HEAD
Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' | Select-Object CurrentBuild, UBR, DisplayVersion
(Get-CimInstance Win32_Processor).Name
whoami /groups
cmake --preset x64-release && cmake --build --preset x64-release --target ProcessScope overhead
```

Pause other work and run one command at a time. Do not start or close programs during the sustained run. The output has no process names.

| Command | Duration | Measures |
| --- | ---: | --- |
| `./out/build/x64-release/overhead.exe overhead 180` | 10 min | Engine processor use at 100, 500 and 1,000 ms |
| `./out/build/x64-release/overhead.exe latency 200` | 10 min | Capture and handoff at the same intervals |
| `./out/build/x64-release/overhead.exe stop 100` | 2 min | Stops while idle, during capture and during delivery |
| `./out/build/x64-release/overhead.exe sustained 300 3600` | 65 min | Private Bytes and handles |
| `./out/build/x64-release/overhead.exe sleep-trial` | 20 s | The sleep check itself, with a simulated sleep |
| `./out/build/x64-release/overhead.exe sleep 600` | up to 10 min | A real sleep and resume, which needs a person |
| `./out/build/x64-release/overhead.exe gui-overhead 180` | 6 min | Processor use of the GUI at 1 and 0.5 seconds |
| `./out/build/x64-release/overhead.exe gui-response 600 100` | 10 min | How long the window takes to answer, also during 100 pause/resume cycles |
| `./out/build/x64-release/overhead.exe gui-sustained 300 3600` | 65 min | Memory, handles, GDI objects and user objects of the GUI |
| `./out/build/x64-release/overhead.exe gui-close 100` | 2 min | Closing the GUI |

Smaller numbers give a quick trial of any mode, but not a result for the record. A trial shows that a mode works. It is too short to judge the limits, and other work on the computer can make it miss one.

The `gui-` modes open `ProcessScope.exe` without taking the foreground and close it at the end. Sign in, leave the session unlocked, and do not touch, cover or minimize the window. Build the probe and the GUI from the same commit, because the probe uses the command numbers of the GUI.

## Method

**Overhead.** The probe runs the engine alone with a consumer that discards each observation. **GUI processor use** below shows the cost of the whole program.

Two counters measure the same period:

- [`QueryProcessCycleTime`](https://learn.microsoft.com/en-us/windows/win32/api/realtimeapiset/nf-realtimeapiset-queryprocesscycletime) counts the cycles of every thread exactly. The probe converts them to time with the highest rate seen on a busy thread. This assumes that the count advances at one constant rate, as it does on processors with an invariant time-stamp counter.
- `GetProcessTimes` needs no conversion, but advances in whole clock ticks of 15.625 ms. A capture takes a few milliseconds and starts when a clock tick ends the wait, so the counter can miss most of the work or overstate it, however long the run is.

The larger value of the two has to meet the target. At 180 seconds and 16 logical processors, one tick is 0.0005% of the machine.

**Latency.** Capture is the duration of `collect_processes()` inside the running engine. Handoff runs from the wake-up call of the [worker](../../src/monitoring_worker.h) until the waiting thread has taken the observation. All percentiles use the nearest rank.

The [console results](#results-at-f432065) used another definition: from the engine's call to its consumer until the waiting thread held the observation, through a hand-off that only the probe had. Do not compare their handoff times directly with later ones.

**Stop.** Every repetition is a new session. Latency runs from the request until the engine's thread has ended. Idle stops are spread over 20 to 920 ms after the first observation. A stop during capture comes just before the collector runs, so it includes a full capture. The number of captures and callbacks must match exactly.

**Sustained run.** The probe runs the engine at 100 ms with a consumer that discards each observation. Once per second, before a capture, it reads its own Private Bytes and handle count into memory reserved before the warmup. It prints the medians of ten equal parts and fits a line through all samples. Growth is the larger of the difference between the first and last samples and that between the first and last medians. It must be at most 5 MiB. The median handle count must not rise. The slope is printed without a limit, because Private Bytes include free memory that the heap keeps.

To find a leak, the probe counts the heap blocks in use before and after the recorded time, through [`Heap32Next`](https://learn.microsoft.com/en-us/windows/win32/api/tlhelp32/nf-tlhelp32-heap32next). It takes the median of five counts each time, because a capture in progress adds blocks for a moment. At most 500 more blocks may be in use afterwards. A leak in every capture of the full run would add at least 7,200 in the GUI and 36,000 in the engine. This check replaced a limit of 16 bytes per capture on the slope, which the GUI [failed without a leak](gui-final-checks.md#long-run). It does not see memory allocated outside the heaps.

**Sleep.** Engines at 1 second and 60 seconds observe a real sleep. The first observation after the resume must have no CPU Usage and come within 2 seconds awake, even though the 60-second engine was not due. The next one at 1 second must have CPU Usage again. The probe finds the resume by reading the Windows clocks itself every 10 ms. The trial first simulates a sleep that the engine notices, and then one that it misses, which the check has to reject.

**GUI processor use.** The probe opens the window, measures it at the default interval of 1 second, chooses 0.5 seconds through the window's menu command and measures again. It counts the whole process, captures included, with the same two counters as the overhead mode. The larger value has to stay within 0.25% of the machine at 1 second and 0.5% at 0.5 seconds.

**GUI response.** At 0.5 seconds, the probe sends an empty message, waits for the answer, pauses for 10 ms and repeats. It keeps the longest wait in each period of 0.5 seconds. Of these, 95% have to be at most 25 ms and none above 100 ms. Then it pauses and resumes monitoring through the window's command, up to 100 ms apart at random. Each command is handled just before the next empty message, so that wait includes it. None may be above 100 ms.

**GUI long run.** At 0.5 seconds, the probe reads the counters of the GUI once per second. The moment within the second is random, so that the samples do not all fall into a capture. Private Bytes, heap blocks and handles have the limits of the sustained run. Counting the blocks of the GUI takes about 15 seconds each time. The median counts of GDI objects and user objects must not rise either. Total memory is printed without a limit. The process counts are the rows in the table, which include ended processes that are still shown.

**GUI closing.** Every repetition starts the program, waits for its window and up to 1 second more at random, and then asks the window to close. The time runs until the process has ended. Of the closes, 95% have to take at most 250 ms and none more than 1 second, and each exit code has to be 0.

**What the `gui-` modes cannot see:**

- The work that Windows does in its own processes to show the window, such as `dwm.exe`, `csrss.exe` and the graphics driver. It is in no number here.
- When something appears on the screen. The response mode shows only that the window's thread answers.
- Where a wait comes from. It includes the time until Windows runs the probe and the window's thread, so other work on the computer makes it longer. A delay that begins and ends between two messages is missed.
- Failed or degraded captures. The probe checks only that the window still shows processes at the end.
- Real mouse and keyboard input, scrolling, open menus and screen readers. The commands arrive as messages.
- Rare moments when closing. A capture takes a few milliseconds of each second, so 100 random closes hit about one. The automated tests cover closing during a capture and during delivery.

## Handoff through the worker

The first run with the [present definition of the handoff](#method), of `latency 200` alone, passed. It used the code of the pull request for [#164](https://github.com/almeidajr/ProcessScope/issues/164).

Windows x64 26H2 build 26300.10253, Ryzen 7 7800X3D, 16 logical processors, Release, standard user, 321 to 331 processes. Every capture was native. The machine was idle apart from background programs.

Milliseconds as median / p95 / maximum over 200 seconds. The targets are a p95 of 25 ms for capture and 5 ms for handoff.

| Interval | Captures | Capture | Handoff |
| --- | ---: | ---: | ---: |
| 100 ms | 2,000 | 3.2894 / 5.0700 / 6.1592 | 0.0097 / 0.0129 / 0.0235 |
| 500 ms | 400 | 4.9750 / 5.7211 / 6.1971 | 0.0111 / 0.0140 / 0.0198 |
| 1,000 ms | 200 | 5.4126 / 5.8790 / 6.5786 | 0.0108 / 0.0144 / 0.0187 |

## Results at f432065

**Console results.** Until version 0.2.0, ProcessScope was a console program. The results below that mention the console, `--monitor`, Ctrl+C or changes describe that program, and the probe no longer measures them.

**Every measured target passed, with no regression found.** These runs follow the [refactor of the modules between capture and output](https://github.com/almeidajr/ProcessScope/issues/79). They used the full `overhead 180` and `latency 200`. The other modes were not repeated.

Windows x64 26H2 build 26300.10253, Ryzen 7 7800X3D, 16 logical processors, Release, standard user, 300 to 324 processes. Every capture was native. The machine was idle apart from background programs.

Shares of the whole machine over 180 seconds, by cycles and by process times:

| Interval | Engine | Target | `ProcessScope.exe`, engine included | Console host | Console overhead by cycles |
| --- | ---: | ---: | ---: | ---: | ---: |
| 100 ms | 0.2389% / 0.2534% | 1.0% | 0.2970% / 0.2626% | 0.0949% / 0.1036% | 0.1529% |
| 500 ms | 0.0494% / 0.0505% | 0.5% | 0.0645% / 0.0608% | 0.0244% / 0.0315% | 0.0396% |
| 1,000 ms | 0.0270% / 0.0336% | 0.25% | 0.0332% / 0.0336% | 0.0156% / 0.0168% | 0.0218% |

Milliseconds as median / p95 / maximum over 200 seconds. The targets are a p95 of 25 ms for capture and 5 ms for handoff.

| Interval | Captures | Capture | Handoff |
| --- | ---: | ---: | ---: |
| 100 ms | 2,000 | 4.3692 / 5.0012 / 5.4172 | 0.0122 / 0.0150 / 0.0351 |
| 500 ms | 400 | 4.2555 / 4.8674 / 5.0367 | 0.0119 / 0.0158 / 0.0255 |
| 1,000 ms | 201 | 1.6026 / 4.3931 / 5.0186 | 0.0118 / 0.0145 / 0.0234 |

**Compared with [6b8202c](#results-at-6b8202c):**

- Every share by cycles and every capture time is lower, but this run also had about 12% fewer processes.
- Engine use by process times at 1,000 ms rose from 0.0293% to 0.0336%, while the exact cycle count fell. That counter can overstate the work, as [Method](#method) explains.
- Some handoff times rose by up to 0.01 ms, with twice as many samples.

**Compared with da094de, the last commit before the refactor,** on the same day with 302 to 308 processes:

- In three alternating runs of `latency 20` per build, the p95 capture was 4.53 to 5.04 ms before and 4.55 to 4.75 ms after. The median at 100 ms was higher after the refactor: 3.69 to 4.40 ms, against 2.23 to 3.41 ms.
- To check that median, a temporary program timed `collect_processes()` alone in ten alternating runs per build. Back to back, a capture took 1.29 ms and 5.56 million cycles in both builds. With 95 ms pauses, both builds mixed captures of about 2 and 4.4 ms. On average 52% were slow before and 57% after, which is within the variation between runs.

The median therefore depends on how many slow captures a run contains, and the collector itself is not slower. Why captures after a pause split into two groups was not investigated.

**Ctrl+C.** At 100 ms, 1 second and 60 seconds, `--monitor` ran for about 5 seconds with its output redirected. Each run exited 0 within 15 ms, with 53, 6 and 1 complete observations and nothing on stderr.

**No arguments.** Redirected to a file, the output kept its format: the header and 304 rows in PID order. It exited 0 with nothing on stderr.

## Results at 6b8202c

These are [console results](#results-at-f432065) too. The sustained run included the text output.

**Every measured target passed.** The [sleep and resume check](#sleep-and-resume) ran later, at 10138fc.

Windows x64 26H2 build 26300.10253, Ryzen 7 7800X3D, 16 logical processors, Release, standard user, 339 to 354 processes. Every capture was native. Three things limit these results:

- Overhead and latency used shorter samples than the commands above: `overhead 60` and `latency 100`. Stop used the full `stop 100`.
- `stall 30 8` ran 8 stalls per scenario instead of 10, at the same time as the unrecorded warmup of the sustained run. It ended at 14:40:50. Recording began at about 14:41:45, so the two did not overlap.
- The engine has changed since. The [CPU Usage limit](accuracy.md#cpu-usage-limit) now allows one clock step per processor, which adds a second integer comparison for a process above 101%. Of these measurements, only overhead and latency were [repeated](#results-at-f432065).

### Overhead

Shares of the whole machine over 60 seconds, by cycles and by process times:

| Interval | Engine | Target | `ProcessScope.exe`, engine included | Console host | Console overhead by cycles |
| --- | ---: | ---: | ---: | ---: | ---: |
| 100 ms | 0.2823% / 0.2815% | 1.0% | 0.3814% / 0.3743% | 0.1362% / 0.1172% | 0.2353% |
| 500 ms | 0.0615% / 0.0570% | 0.5% | 0.0810% / 0.0716% | 0.0445% / 0.0439% | 0.0641% |
| 1,000 ms | 0.0309% / 0.0293% | 0.25% | 0.0425% / 0.0391% | 0.0338% / 0.0326% | 0.0455% |

One clock tick is 0.0016% of the machine over 60 seconds.

### Latency

Milliseconds as median / p95 / maximum over 100 seconds. The targets are a p95 of 25 ms for capture and 5 ms for handoff.

| Interval | Captures | Capture | Handoff |
| --- | ---: | ---: | ---: |
| 100 ms | 1,000 | 5.0506 / 5.2828 / 5.9272 | 0.0118 / 0.0149 / 0.0252 |
| 500 ms | 200 | 4.9272 / 5.1459 / 5.7170 | 0.0118 / 0.0146 / 0.0216 |
| 1,000 ms | 101 | 2.4485 / 5.3572 / 5.6425 | 0.0116 / 0.0149 / 0.0157 |

The median capture at 1,000 ms took half as long as the others, with a similar p95. The cause was not investigated.

### Stop

Milliseconds over 100 repetitions each. No capture started and no callback ran after a stop. The target is a p95 below 100 ms for idle stops.

| Stop during | Interval | Median | p95 | Maximum |
| --- | ---: | ---: | ---: | ---: |
| Idle | 1 s | 0.1347 | 0.1895 | 0.2861 |
| Idle | 60 s | 0.1262 | 0.1744 | 0.1935 |
| Capture | 100 ms | 4.2629 | 5.4766 | 6.8080 |
| Delivery | 100 ms | 0.0993 | 0.1673 | 0.2295 |

### Stalled display

The probe had a `stall` mode for a hand-off of its own, until its `latency` mode began to measure the shipped worker. [Automated tests](../../tests/monitoring_worker_test.cpp) cover the rules that the worker follows, which do not include exact counts of failures. The mode worked as follows. Three independent engines run at the same time at 100 ms:

- *Healthy* stalls after each display. The next display must show the newest observation, a gap in the numbers and a comparison with the preceding capture. An added process whose CPU time grows by a different step in every capture shows which two captures were compared.
- *Interrupted* also replaces captures with failures and then with Tool Help fallbacks during the middle third of each stall. The next display must show current native data and a summary with the exact counts. The summary has a fixed size.
- *Stopped* stops the engine halfway through a stall and discards the pending observation. The display must find nothing when it wakes up.

All 8 stalls of each scenario passed:

- *Healthy* and *interrupted* skipped 298 to 300 observations per stall. The next display showed an observation that was 9 to 106 ms old and compared with the capture 93 to 108 ms before it.
- *Interrupted* summarized 50 failed and 50 or 51 degraded attempts, two warnings and one recovery each time.
- *Stopped* had pending data every time and never refreshed the display afterwards.

### Sustained run

One sample per second for 60 minutes, after a 5-minute warmup, in ten parts of 6 minutes. The engine made 38,990 captures including the warmup, about 10 fewer than scheduled.

| Part | Median Private Bytes | Range | Processes |
| ---: | ---: | ---: | ---: |
| 1 | 5,627,904 | 2,686,976–6,873,088 | 342–345 |
| 2 | 5,615,616 | 2,617,344–6,586,368 | 341–343 |
| 3 | 5,558,272 | 2,600,960–6,537,216 | 340–346 |
| 4 | 5,447,680 | 3,002,368–7,311,360 | 341–346 |
| 5 | 5,271,552 | 2,920,448–7,196,672 | 340–344 |
| 6 | 5,271,552 | 3,026,944–7,196,672 | 340–345 |
| 7 | 5,271,552 | 2,830,336–7,196,672 | 341–345 |
| 8 | 5,283,840 | 3,043,328–8,044,544 | 341–347 |
| 9 | 5,345,280 | 2,957,312–9,011,200 | 342–348 |
| 10 | 5,296,128 | 2,961,408–7,086,080 | 341–349 |

- **Growth:** the last sample was 92.0 KiB above the first, against a target of at most 5 MiB. The last median was 324 KiB below the first.
- **Slope:** 112.3 KiB per hour, or 3.19 bytes per capture with a standard error of 1.14. This is below the limit at that time, 16 bytes, but positive, at 2.8 standard errors. The error assumes independent samples, so it may be too small. The medians did not rise steadily. One hour cannot rule out slow growth of this size.
- **Handles:** 66 in every sample.

### Sleep and resume

The check passed at 10138fc on the same machine. A script put it into S3 sleep for 65.9 seconds and woke it with a timer, instead of a person using the Start menu.

| Interval | First observation after the resume | Its CPU Usage and changes | Next observation |
| --- | ---: | --- | --- |
| 1 s | 230 ms | None for all 349 processes | 1,018 ms later, with CPU Usage for 348 of 350 |
| 60 s | 404 ms | None for all 349 processes | Not due during the check |

Modern Standby was not tested, because this machine does not support it.
