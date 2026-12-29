# Verify memory counters before every release

Run these manual checks on Windows x64 for each release candidate. **Block release on unexplained discrepancies.** Keep live comparisons outside CI. The [original experiment](https://github.com/almeidajr/ProcessScope/blob/ef80d9cc6c6c3c31279c36fe10ae46b525e5a69b/docs/research/native-memory.md) tested a prototype. This [probe](verify.cpp) links the shipping collector so changes to units or field selection reach the comparison.

## Raw bytes

Use an unelevated x64 Developer PowerShell from the repository root with the [build prerequisites](../../README.md#build-and-run). A separate standard-user account is recommended but optional. Save the revision, Windows build, token context and results with the release evidence. Keep account details and unrelated process names private.

```powershell
git rev-parse HEAD
Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' | Select-Object CurrentBuild, UBR, DisplayVersion
whoami /groups
whoami /priv
cmake --preset x64-release && cmake --build --preset x64-release --target ProcessScope
cl /nologo /O2 /MD /EHsc /std:c++23 /W4 /WX /permissive- /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /Isrc /Iout/build/x64-release/vcpkg_installed/x64-windows/include docs/research/verify.cpp out/build/x64-release/snapshot.lib mincore.lib /Foout/verify.obj /Feout/verify.exe
Copy-Item out/verify.exe out/prova-雪.exe -Force
./out/verify.exe > out/results.txt
$LASTEXITCODE
Get-Content out/results.txt
```

Stop on any failed command. Two consecutive children pause at events in three stages. Stage 0 waits at baseline. Stage 1 reserves and commits 32 MiB without touching it. Stage 2 writes one byte per page to bring that memory into the Working Set. Confirm that commitment and residency changed independently.

For each of ten captures per stage the probe reads [PSAPI WorkingSetSize and PrivateUsage](https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex) on the original child handle before and after calling the public [`collect_processes()`](../../src/collection.h). Compare both byte counts from the child's `process_row` before display rounding. Record unequal endpoints separately as unstable and repeat if necessary. Equal endpoints cannot exclude changes in between. Require exit 0, at least one stable pair per child and stage, and exact agreement for every stable pair. Investigate any missing or renamed child, fallback, timeout or mismatch. Retain failing samples.

## Console and fresh capture

In the same unelevated interactive console, allow enough scrollback for both tables. Leave command output attached to the console. Start a Unicode-named copy of the command interpreter waiting on its own input pipe.

```powershell
Copy-Item $env:ComSpec out/prova-é.exe -Force
$start = [Diagnostics.ProcessStartInfo]::new("$PWD/out/prova-é.exe", '/d /q')
$start.RedirectStandardInput = $true
$start.RedirectStandardOutput = $true
$child = [Diagnostics.Process]::Start($start)
$old = $child.Id
function Show-Snapshot {
    $app = Start-Process ./out/build/x64-release/ProcessScope.exe -NoNewWindow -PassThru -Wait
    "ProcessScope.exe PID $($app.Id), exit $($app.ExitCode), tracking prova-é.exe PID $old"
}
try {
    Show-Snapshot
} finally {
    $child.StandardInput.WriteLine('exit')
    $child.WaitForExit()
    $child.Dispose()
}
Show-Snapshot
```

Require exit 0 and a measured row with each invocation's own PID and full executable name. Require the exact child PID and full name on the first run and absence of that pair on the second. A PID alone can be reused.

## Evidence for e216603

Windows x64 26H2 build 26300.10253, Release, medium integrity, Administrators deny-only, no SeDebugPrivilege listed. All 60 brackets were stable and matched both PSAPI values exactly. No fallback, unstable samples or discrepancies. Each row below represents ten identical observations in bytes.

| Stage | PID 29380 Working Set | Private Bytes | PID 28856 Working Set | Private Bytes |
| --- | ---: | ---: | ---: | ---: |
| Waiting | 5,238,784 | 753,664 | 4,661,248 | 704,512 |
| Committed | 5,238,784 | 34,373,632 | 4,661,248 | 34,324,480 |
| Touched | 38,793,216 | 34,373,632 | 38,215,680 | 34,324,480 |

Both sources showed 65,536 bytes of extra process commitment beyond the allocation, as in the prototype. The cause is unknown. Touching pages raised each Working Set by exactly 33,554,432 bytes with unchanged Private Bytes.

PowerShell console screen-buffer readback in a dedicated hidden console confirmed both ProcessScope.exe rows (PIDs 18768 and 33236), both exits 0 and the full prova-é.exe row (PID 35624) only on the first run. This checks Unicode characters in the console buffer. Font rendering, other builds and a separate standard-user account remain untested.
