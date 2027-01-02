# PROTOTYPE. Does the real program run in each look, and do all keys work without a crash? Minimized, so it disturbs nobody.
$all = & "$PSScriptRoot/Show-Window.ps1" -Look 1, 2, 3, 4 -Minimized
Start-Sleep 2
foreach ($p in $all) {
    $p.Refresh(); $before = $p.MainWindowTitle
    foreach ($key in 0x77, 0x76, 0x78, 0x73, 0x71, 0x71, 0x71, 0x75, 0x75) { $null = [Look.Native]::PostMessageW($p.MainWindowHandle, 0x100, $key, 0) }
    Start-Sleep -Milliseconds 700; $p.Refresh()
    "$before`n  ->  $($p.MainWindowTitle), running: $(-not $p.HasExited)"
    $null = $p.CloseMainWindow(); if (-not $p.WaitForExit(5000)) { 'did not close'; $p.Kill() }; "  exit $($p.ExitCode)"
}
