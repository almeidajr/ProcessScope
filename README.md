# ProcessScope

ProcessScope is an early-stage Windows process explorer intended to provide a lightweight, developer-focused view of running processes. It is also a project for learning modern C++ and native Windows development.

## Direction

The intended scope includes exploring process details and hierarchy, monitoring CPU and memory usage, and inspecting information such as loaded modules, connections, and command lines. These are goals, not implemented features.

## Current status

Run ProcessScope without elevation to print a fresh Process Snapshot sorted by numeric PID. Each row shows the PID, two current memory measurements and the full executable name. Control and text direction characters appear as visible escapes. Files and pipes receive UTF-8 without a byte order mark.

- **Working Set** counts pageable memory resident in RAM. Shared pages can appear in multiple rows.
- **Private Bytes** counts private committed memory, including memory outside the Working Set. It does not measure pagefile use.

Both columns use MiB (1,048,576 bytes), rounded to two decimals with ties up. `0.00` means exactly zero. `<0.01` means a positive value that would round to zero.

A private resident page can contribute to both columns. Adding them double-counts some memory, and their difference does not measure sharing. One snapshot cannot establish a leak or predict how much RAM exiting a process would free.

ProcessScope reads each PID, name and pair of counters from the same Windows record, even if the process exits before display. Rows can reflect different moments during collection. ProcessScope treats the native WorkingSetSize and PrivatePageCount fields as bytes. Structural checks cannot detect changes to their units on untested Windows builds.

If native collection fails, ProcessScope prints a fresh Tool Help list with `N/A` in both columns throughout and one warning on stderr. If both sources fail, it reports both causes on stderr and prints no table. Collection, print and flush failures return a nonzero exit status. Output failures can leave a partial table.

### Options

| Command | Behavior |
| --- | --- |
| `ProcessScope.exe` | Print one Process Snapshot |
| `ProcessScope.exe --monitor` | Monitor every 1,000 ms |
| `ProcessScope.exe --monitor --interval 500` | Monitor at the given whole number of milliseconds, at least 100 |
| `ProcessScope.exe --help` | Print usage |

ProcessScope rejects any other arguments, prints the problem and usage on stderr and exits with a nonzero status.

### Continuous monitoring

Run `ProcessScope.exe --monitor` to capture immediately and then at each [interval](#options) until Ctrl+C, which exits with status zero. Each capture appends a numbered Monitoring Observation, starting with a line such as:

```text
Observation 12 | 14:32:05.123 | 1003 ms | Successful
```

The line shows the observation number, the local time when the capture completed, the actual time since the previous observation (`N/A` for the first) and the outcome:

- **Successful** has a fresh table with CPU Usage and the memory measurements described above.
- **Degraded** has a fresh Tool Help list with `N/A` in the CPU and memory columns because native collection failed.
- **Failed** has no table because both sources failed.

Rows are sorted by numeric PID. The Change column compares each table with the one before it:

| Change | Meaning |
| --- | --- |
| Blank | No earlier table to compare with, or the same process as before |
| `+` | The process appeared |
| `−` | The process went away. Shown once with its previous PID and name, and `N/A` in the CPU and memory columns |
| `?` | The PID is in both tables, but ProcessScope cannot tell whether it is the same process |

ProcessScope identifies a process by its PID and creation time. If Windows gave a PID to a new process between captures, the old one is marked `−` directly above the new one marked `+`, even if both have the same name. The `?` marker means that a creation time is missing, which is the case for every process in a degraded capture. The first table after a failed capture is a new starting point and marks no changes.

A process that starts and exits between two captures never appears.

The CPU column shows CPU Usage: the time a process spent running in user and kernel mode since the previous observation, as a share of the time that actually elapsed on all active logical processors. A process that keeps one of 16 logical processors busy shows about 6.3%. Values are not smoothed.

- `0.0%` means that the process used no processor time that Windows recorded.
- `<0.1%` means a positive value below 0.1%. Other values are rounded to one decimal with ties up.
- `N/A` means that there is no trustworthy value. CPU Usage needs the same process with valid times in two consecutive observations without a sleep between them, so the first table, the first table after the computer resumes from sleep and the rows marked `+`, `−` or `?` have none. The next observation can show a value again.

CPU Usage is also `N/A` for PID 0, which stands for idle time, and when the processor count changed, a recorded time went backwards or the result is too high to be explained by timing. Windows counts processor time in steps of 15.625 ms, so a result can include one step too many for each processor. ProcessScope accepts up to that much above 100%, or up to 101% if that is more, and shows it as `100.0%`. The limit is about 101.6% for one second between observations and 115.6% for 100 ms.

The numbers can differ from Task Manager, whose exact formula is not documented and whose samples cover different moments.

ProcessScope reads the creation, user and kernel times from the same native record as the other values. Windows reserves those three fields, so a future Windows version could change them without notice.

After a degraded or failed capture, monitoring tries again at the next scheduled capture. Stderr receives one warning when a problem starts and another whenever the outcome or its cause changes, then one message when native collection recovers. The schedule is fixed from the start of monitoring. If a capture or slow output overruns, ProcessScope skips the missed captures and does not number them.

When the computer wakes from sleep, ProcessScope captures within about a second, restarts the schedule from that capture, and reports no changes or CPU Usage for it. A capture that the sleep interrupted has none either. The elapsed time still includes the sleep.

Files and pipes receive each observation as soon as it is complete. A print failure, flush failure or unrecoverable error stops monitoring with a nonzero exit status.

## Build and run

ProcessScope targets Windows x64 and uses C++23. Install Visual Studio with the Desktop development with C++ workload, MSVC Build Tools 14.52 (compiler 19.52.37029) or newer, and a Windows SDK. Use CMake 4.5 or newer, Ninja, and vcpkg. If Visual Studio bundles an older CMake, install CMake separately and put it first on `PATH`. The vcpkg manifest supplies the Windows Implementation Library (WIL) and GoogleTest.

From an x64 Visual Studio developer shell, configure and build with the shared presets:

```powershell
cmake --preset x64-debug
cmake --build --preset x64-debug
ctest --test-dir out/build/x64-debug --output-on-failure
./out/build/x64-debug/ProcessScope.exe
./out/build/x64-debug/ProcessScopeGui.exe
```

`ProcessScope.exe` is the console program described above. `ProcessScopeGui.exe` opens a window that monitors the same values continuously. It follows the Windows light, dark and contrast settings, and needs no options.

Use `x64-release` for a Release build. In Visual Studio, select the matching preset and run the `ProcessScope` or `ProcessScopeGui` target. The IDE also needs to use CMake 4.5 or newer.

The shared `x64-debug` and `x64-release` presets require `VCPKG_ROOT` to point to a vcpkg installation. Machine-specific settings can be placed in the gitignored `CMakeUserPresets.json`; the local presets on this machine use Visual Studio's bundled vcpkg.

## Contributing

See the [contributing guide](CONTRIBUTING.md) for the issue and pull request workflow.
