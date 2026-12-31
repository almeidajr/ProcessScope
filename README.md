# ProcessScope

ProcessScope is an early-stage Windows process explorer intended to provide a lightweight, developer-focused view of running processes. It is also a project for learning modern C++ and native Windows development.

## Direction

The intended scope includes exploring process details and hierarchy, monitoring CPU and memory usage, and inspecting information such as loaded modules, connections, and command lines. These are goals, not implemented features.

## Current status

ProcessScope opens one window with a live table of every process that Windows lists. It needs no elevation and has no options. The window follows the Windows light, dark and contrast settings, display scaling and text size.

| Column | Meaning |
| --- | --- |
| Name | The executable name. Control and text direction characters appear as visible escapes |
| PID | The process identifier |
| CPU | The share of all logical processors that the process used since the previous capture |
| Working Set | Pageable memory resident in RAM. Shared pages can appear in multiple rows |
| Private Bytes | Private committed memory, including memory outside the Working Set. It does not measure pagefile use |

### Using the window

- **Pause** and **Resume** stop and start monitoring. **Interval** sets the time between captures to 0.5, 1, 2 or 5 seconds.
- Choose a column heading to sort by it, and again to reverse the order.
- Type in the box beside **Interval** to show only the processes whose name contains the text or whose PID starts with it. Upper and lower case of A to Z count as equal, and spaces around the text do not count. The status line then says how many processes match, such as `Processes: 12 of 312`. The filter is empty at every start.
- The context menu of a row copies it, sorts the table and updates the row order. Ctrl+C copies the selected row and F5 updates the order. In the filter box, Ctrl+C copies the selected text instead.
- Ctrl+F goes to the filter box and selects its text. In the box, Esc clears the filter and goes to the table. Enter or Down keeps the filter and goes to the table.
- Values change with every capture, but rows move at most every 5 seconds. They stay in place while you use the table and for 3 seconds afterwards. While a screen reader runs, they move only when you sort, change the filter or update the order. These commands move the rows at once.

A process is marked for about 3 seconds after a change:

| Mark | Meaning |
| --- | --- |
| `(new)` | The process appeared |
| `(ended)` | The process went away |
| `(may have restarted)` | The PID is still in use, but ProcessScope cannot tell whether it is the same process |

ProcessScope identifies a process by its PID and creation time. If Windows gives a PID to a new process between two captures, the old one ends and the new one appears, even if both have the same name. A process that starts and exits between two captures never appears.

### What the numbers mean

**Memory** is in MiB (1,048,576 bytes), rounded to one decimal with ties up. `0.0` means exactly zero. `<0.1` means a smaller positive value. A private resident page can contribute to both columns. Adding them double-counts some memory, and their difference does not measure sharing. One capture cannot establish a leak or predict how much RAM exiting a process would free.

**CPU Usage** is the time a process spent running in user and kernel mode since the previous capture, as a share of the time that actually elapsed on all active logical processors. A process that keeps one of 16 logical processors busy shows about 6.3%. Values are not smoothed.

- `0.0%` means that the process used no processor time that Windows recorded.
- `<0.1%` means a positive value below 0.1%. Other values are rounded to one decimal with ties up.
- `N/A` means that there is no trustworthy value. CPU Usage needs the same process with valid times in two consecutive captures, without a sleep or a pause between them. The next capture can show a value again.

CPU Usage is also `N/A` for PID 0, which stands for idle time, and when the processor count changed, a recorded time went backwards or the result is too high to be explained by timing. Windows counts processor time in steps of 15.625 ms, so a result can include one step too many for each processor. ProcessScope accepts up to that much above 100%, or up to 101% if that is more, and shows it as `100.0%`. The limit is about 101.6% for one second between captures and 103.1% for 0.5 seconds.

The numbers can differ from Task Manager, whose exact formula is not documented and whose samples cover different moments.

ProcessScope reads the PID, name, memory counters and times of a process from the same Windows record, even if the process exits before display. Rows can reflect different moments during a capture. ProcessScope treats the native WorkingSetSize and PrivatePageCount fields as bytes. Windows reserves the creation, user and kernel times, so a future version could change them without notice. Structural checks cannot detect such changes on untested Windows builds.

### Problems and sleep

If native collection fails, ProcessScope shows a fresh Tool Help list with `N/A` for CPU Usage and memory. If both sources fail, the table keeps the last processes. A message below the table gives the cause, and monitoring tries again at the next scheduled capture. After an error that ends monitoring, **Resume** starts it again.

The schedule is fixed from the start of monitoring. If a capture overruns, ProcessScope skips the missed ones. When the computer wakes from sleep, it captures within about a second and restarts the schedule from that capture, which has no CPU Usage. A capture that the sleep interrupted has none either.

## Build and run

ProcessScope targets Windows x64 and uses C++23. Install Visual Studio with the Desktop development with C++ workload, MSVC Build Tools 14.52 (compiler 19.52.37029) or newer, and a Windows SDK. Use CMake 4.5 or newer, Ninja, and vcpkg. If Visual Studio bundles an older CMake, install CMake separately and put it first on `PATH`. The vcpkg manifest supplies the Windows Implementation Library (WIL) and GoogleTest.

From an x64 Visual Studio developer shell, configure and build with the shared presets:

```powershell
cmake --preset x64-debug
cmake --build --preset x64-debug
ctest --test-dir out/build/x64-debug --output-on-failure
./out/build/x64-debug/ProcessScope.exe
```

Use `x64-release` for a Release build. In Visual Studio, select the matching preset and run the `ProcessScope` target. The IDE also needs to use CMake 4.5 or newer.

The shared `x64-debug` and `x64-release` presets require `VCPKG_ROOT` to point to a vcpkg installation. Machine-specific settings can be placed in the gitignored `CMakeUserPresets.json`; the local presets on this machine use Visual Studio's bundled vcpkg.

## Contributing

See the [contributing guide](CONTRIBUTING.md) for the issue and pull request workflow.
