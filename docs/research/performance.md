# Process Snapshot performance on Windows x64

[Issue #44](https://github.com/almeidajr/ProcessScope/issues/44) measures the release [collector](../../src/collection.cpp) and the text table of the former console program at e216603. Use these results for comparison on similar hardware and loads. No latency threshold applies. The probe has dropped its table stage since, so it no longer prints render times. The results below are console results.

## Method

Windows x64 26H2 build 26300.10253, filtered medium-integrity token, Ryzen 7 7800X3D (8 cores, 16 logical processors), 31.1 GiB usable RAM. MSVC 19.52.37035, Windows SDK 10.0.26100.0. Each stage starts a fresh [probe](performance.cpp) in the same session. PowerShell starts the requested number of sleeping copies without visible windows, lets them settle for two seconds and checks that they survive the stage. It stops, waits for and disposes each child before the next stage.

- After ten warmups, time 200 fresh pairs with `steady_clock`. Collection runs through return of an owned `collected_snapshot` from `collect_processes()`. Rendering moved those rows into `process_table`, which no longer exists, and included sorting, formatting and releasing the moved snapshot. Exclude command startup, output and checks. Reject fallback or failure.
- Record process counts for all timed captures. Sample probe handles after warmup and each timed pair. The launcher owns all child handles. Its counts are outside this measurement.
- After timing, repeat collection twice with a forwarding query function through the [internal collector](../../src/collection_detail.h). Count retries after the initial 65,536-byte call and copy the successful buffer. Sum thread counts using offsets only after the collector accepts the records. These two observations describe nearby loads and cannot establish retries or thread counts for every timed call.

## Results

Times in microseconds show median / p95. Average the middle two for the median and take nearest rank for p95 (190th of 200). Process ranges cover timed calls. Threads, final buffer capacity and used bytes come from the two subsequent captures. Both agreed except for the capacity range shown.

| Run | Children | Processes | Threads | Collect µs | Render µs | Capacity (B) | Used (B) |
|---|---:|---:|---:|---:|---:|---:|---:|
| 1 | 0 | 355–359 | 6666 | 2593.2 / 4179.8 | 579.4 / 661.8 | 831752 | 766216 |
| 1 | 32 | 419 | 6851 | 2575.1 / 3432.6 | 668.3 / 756.7 | 888280 | 822744 |
| 1 | 128 | 611–615 | 7447 | 2891.1 / 4346.3 | 733.4 / 988.1 | 1061144 | 995608 |
| 1 | 0 after cleanup | 355 | 6710 | 1924.8 / 2490.3 | 350.4 / 636.4 | 835272 | 769736 |
| 2 | 0 | 355 | 6710 | 2273.1 / 2926.3 | 487.0 / 651.8 | 835272 | 769736 |
| 2 | 32 | 421–422 | 6923 | 2498.4 / 3035.7 | 537.5 / 776.5 | 895336–895416 | 829800 |
| 2 | 128 | 611 | 7450 | 2712.1 / 3446.5 | 647.1 / 977.4 | 1061384 | 995848 |
| 2 | 0 after cleanup | 355 | 6704 | 1923.1 / 2449.4 | 355.4 / 630.6 | 834792 | 769256 |

All 16 diagnostic captures took one retry. In run 2 at 32 children, one allocation exceeded the final result by 65,616 bytes, 80 more than the usual 65,536 bytes of headroom. This is consistent with a changing size estimate between attempts.

The 128 children added about 256 processes. A separate check with 32 children found a `conhost.exe` for each distinct child PID via `Win32_Process.ParentProcessId`, despite hidden windows. Two seconds after cleanup, none of those 32 hosts remained. Include this harness overhead when comparing workloads.

Within every stage the probe held 50 handles at every check. Both cleanup stages returned to 355 processes and roughly 770 kB of records. There was no progressive handle growth over 200 pairs per process. These observations cannot exclude heap retention or longer-term growth. They also cannot explain the five additional handles in the [earlier in-process launcher](https://github.com/almeidajr/ProcessScope/blob/ef80d9c/docs/research/native-memory.md#cost-and-cleanup).

Collection dominated rendering throughout. From the initial baseline to 128 children, median collection rose 11–19% and rendering rose 27–33%, while process counts grew about 72% and thread counts about 11–12%. At 32 children the first collection median actually fell by 18 µs. Even the two unloaded stages with 355 processes and 6710 threads differed by 348 µs in median collection. Background scheduling, CPU frequency and cache state were uncontrolled. The data do not isolate the cost of one additional process or support a latency guarantee.

## Reproduce

Follow the [build prerequisites](../../README.md#build-and-run). From a non-elevated x64 VS Developer PowerShell in the repository root, pause concurrent builds and run the following. The idle copies time out after 60 seconds if the launcher is interrupted.

```powershell
cmake --preset x64-release
cmake --build --preset x64-release --target snapshot
cl /nologo /O2 /MD /EHsc /std:c++23 /W4 /WX /permissive- /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /Isrc docs/research/performance.cpp out/build/x64-release/snapshot.lib /Foout/performance.obj /Feout/performance.exe

$idle = [System.Diagnostics.ProcessStartInfo]::new((Resolve-Path ./out/performance.exe).Path, '--idle')
$idle.UseShellExecute = $false
$idle.CreateNoWindow = $true
foreach ($run in 1, 2) {
    foreach ($load in 0, 32, 128, 0) {
        $children = @()
        try {
            for ($i = 0; $i -lt $load; $i++) {
                $children += [System.Diagnostics.Process]::Start($idle)
            }
            Start-Sleep -Seconds 2
            "Run $run, $load idle children"
            ./out/performance.exe
            if ($LASTEXITCODE -ne 0 -or $children.HasExited -contains $true) {
                throw 'Probe failed or child exited early'
            }
        } finally {
            foreach ($child in $children) {
                if (!$child.HasExited) { $child.Kill() }
                $child.WaitForExit()
                $child.Dispose()
            }
        }
    }
}
```
