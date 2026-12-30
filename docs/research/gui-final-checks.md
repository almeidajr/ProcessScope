# Final GUI checks

These checks decide whether the [native window](https://github.com/almeidajr/ProcessScope/issues/109) can replace the console. [Issue 128](https://github.com/almeidajr/ProcessScope/issues/128) lists them. An agent ran them with real mouse and keyboard input on a Release build and compared screenshots. The maintainer accepted the results, including what was not tested.

## Results at 5328c4e

**Every check passed except one: the long run failed its limit for an upward trend in Private Bytes, twice.** A count of the heap blocks in use found [no leak](#long-run). The maintainer accepted the result, and the check now [counts blocks](overhead.md#method) instead of limiting the slope.

Windows x64 26H2 build 26300.10253, Ryzen 7 7800X3D, 16 logical processors, Release, standard user, one 1920 × 1080 display.

### Measurements

The [probe](overhead.md) measured the visible window with 312 to 338 processes.

| Measurement | Result | Limit |
| --- | ---: | ---: |
| Processor use over 180 s at 1 s, by cycles / process times | 0.0807% / 0.0825% | 0.25% |
| Processor use over 180 s at 0.5 s, by cycles / process times | 0.1608% / 0.1622% | 0.5% |
| Longest wait in each interval over 10 min, p95 / maximum | 7.4 / 8.0 ms | 25 / 100 ms |
| Wait during 100 pause/resume cycles, maximum | 4.4 ms | 100 ms |
| Closing 100 times, p95 / maximum | 34.2 / 87.7 ms | 250 ms / 1 s |

During all runs but the closing one, the window was visible at nine points in every check, once per 2 seconds. An earlier response run also passed, with a maximum of 38.1 ms, but does not count because something covered the window for a while.

### Long run

Two runs of `gui-sustained 300 3600`, each with 3,600 samples:

| | First run | Second run | Limit |
| --- | ---: | ---: | ---: |
| Median Private Bytes, first / last part | 5,419,008 / 5,443,584 | 5,226,496 / 5,894,144 | |
| Growth | 604 KiB | 2,000 KiB | 5 MiB |
| Slope per capture | **30.5 bytes, failed** | **137.2 bytes, failed** | 16 bytes |
| Handles | 207 throughout | 207 throughout | No rise |
| GDI / user objects | 30 / 26 throughout | 29 / 25 throughout | No rise |

The medians rose in steps and not steadily. In the second run, the median rose by 672 KiB between the second and third parts and then by only 12 KiB until the end.

Private Bytes include free memory that the heap keeps. To tell the two apart, a temporary copy of the program counted the blocks in use on all its heaps with `HeapWalk`:

| Copy | Captures | Blocks in use, first to last | Private Bytes, first to last |
| --- | ---: | ---: | ---: |
| Every 0.5 s for 60 minutes, during the second run | 7,249 | 6,037 to 5,938 | 5,025,792 to 6,311,936 |
| About every 15 ms | 2,701 | 5,927 to 5,938 | 5,013,504 to 5,419,008 |
| About every 15 ms, while 682 processes started and ended | 3,230 | 5,923 to 5,931 | 4,894,720 to 5,431,296 |
| About every 15 ms, with a planted leak of 24 bytes as often | 2,701 | 6,634 to 9,341 | 4,628,480 to 5,603,328 |

A leak of one block per capture would have added thousands of blocks, as the planted one did. The hour ended with 99 fewer blocks and 13.5 KiB less in use, while Private Bytes of the same process grew by 1.2 MiB. The growth is therefore memory that the heap keeps, not memory that the program loses. `HeapWalk` does not see memory allocated outside the heaps, and an hour cannot show whether the steps end.

### Checks on the desktop

| Check | Result |
| --- | --- |
| Keyboard | Passed: Tab, Space, F5, Ctrl+C, Escape, Alt+P, Alt+I, Alt+F4, Shift+F10 and the Menu key |
| Light, dark and one contrast theme, switched while running | Passed, including popup menus, mouse hover, the command bar and the message bar |
| 100% and 150% scaling, changed while running | Passed, also at 175% |
| 225% text size at 100% scaling | Passed, both set before the start and changed while running |
| Copying a row whose process ended while the menu was open | Passed |
| Icon in the title bar, taskbar and Alt+Tab, on light and dark | Passed |
| Real sleep | Passed twice, [see below](#sleep-and-resume) |

- **Text size:** at 579899f, a change while running left the buttons and the status line partly covered. [Pull request 131](https://github.com/almeidajr/ProcessScope/pull/131) fixed it. Afterwards, the layout matched that of a new window in 15 of 15 changes.
- **Alt+R:** another program on this computer reserves this shortcut, so it did not reach the window. Resume worked with Tab and Space.

### Sleep and resume

A timer woke the computer from S3 sleep, instead of a person. The session was locked after waking.

| Program | Asleep | Table updated after the resume | CPU Usage |
| --- | ---: | ---: | --- |
| Release build | 58.5 s | At most 1.85 s | Already in this first update |
| Copy with time stamps | 58.6 s | 1.19 s | With the next observation, 0.6 s later |

The limit is 2 seconds. The 1.85 seconds are an upper bound, calculated from the time of the resume in the Windows event log. In the copy, one update of the window took 4.3 seconds of time awake: 3.2 before the sleep and 1.1 after it. Monitoring continued during that time, so the window then reported three skipped observations. In the Release build, the first observation after the resume was one of them, and the window showed the next one, which already had CPU Usage. Which Windows call waits was not investigated.

### Not tested

- 200% scaling, and 225% text size at 200%. This display offers at most 175%.
- Two monitors with different scaling. Only one was connected.
- Windows 11 26H1.

The [screen reader attempt](https://github.com/almeidajr/ProcessScope/issues/127#issuecomment-8225334664) ran Narrator on a GitHub runner.
