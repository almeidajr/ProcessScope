# PROTOTYPE for https://github.com/almeidajr/ProcessScope/issues/241. Opens A, B and C side by side with the real processes.
# F8 switches the rows of the active window, F7 makes them taller.
param([switch]$Minimized)
Add-Type -Name Native -Namespace Rows -MemberDefinition @'
[DllImport("user32")] public static extern bool MoveWindow(IntPtr w, int x, int y, int cx, int cy, bool r);
[DllImport("user32")] public static extern bool PostMessageW(IntPtr w, uint m, IntPtr a, IntPtr b);
[DllImport("user32")] public static extern bool SetProcessDPIAware();
[DllImport("user32")] public static extern int GetSystemMetrics(int i);
'@
$null = [Rows.Native]::SetProcessDPIAware()
$width = [int]([Rows.Native]::GetSystemMetrics(0) / 3)
$env:PROTOTYPE_TITLE = 1
$i = 0
foreach ($rows in 'A', 'B', 'C') {
    $env:PROTOTYPE_ROWS = $rows
    $style = if ($Minimized) { 'Minimized' } else { 'Normal' }
    $process = Start-Process "$PSScriptRoot/out/build/local-x64-release/ProcessScope.exe" -PassThru -WindowStyle $style
    while (-not $process.MainWindowHandle -and -not $process.HasExited) { Start-Sleep -Milliseconds 50; $process.Refresh() }
    if (-not $Minimized) { $null = [Rows.Native]::MoveWindow($process.MainWindowHandle, $width * $i++, 0, $width, 900, $true) }
    $process
}
$env:PROTOTYPE_ROWS = $env:PROTOTYPE_TITLE = $null
