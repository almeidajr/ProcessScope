# PROTOTYPE. Does the real program run in each variant, and does F8 switch it?
$all = & "$PSScriptRoot/Show-Rows.ps1" -Minimized
Start-Sleep 2
foreach ($p in $all) {
    $p.Refresh(); $before = $p.MainWindowTitle
    foreach ($key in 0x77, 0x76) { $null = [Rows.Native]::PostMessageW($p.MainWindowHandle, 0x100, $key, 0) }
    Start-Sleep -Milliseconds 400; $p.Refresh()
    "$before  ->  $($p.MainWindowTitle), running: $(-not $p.HasExited)"
    $null = $p.CloseMainWindow(); if (-not $p.WaitForExit(5000)) { 'did not close'; $p.Kill() }; "exit $($p.ExitCode)"
}
