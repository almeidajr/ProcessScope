# PROTOTYPE for https://github.com/almeidajr/ProcessScope/issues/233. Opens the current look beside the Fluent one, with the
# real processes. The title bar lists the keys.
param([int[]]$Look = (1, 4), [switch]$Minimized)
Add-Type -Name Native -Namespace Look -MemberDefinition @'
[DllImport("user32")] public static extern bool MoveWindow(IntPtr w, int x, int y, int cx, int cy, bool r);
[DllImport("user32")] public static extern bool PostMessageW(IntPtr w, uint m, IntPtr a, IntPtr b);
[DllImport("user32")] public static extern bool SetProcessDPIAware();
[DllImport("user32")] public static extern int GetSystemMetrics(int i);
'@
$null = [Look.Native]::SetProcessDPIAware()
$width = [Math]::Min([int]([Look.Native]::GetSystemMetrics(0) / $Look.Count), 1100); $i = 0
foreach ($number in $Look) {
    $env:PROTOTYPE_LOOK = $number
    $process = Start-Process "$PSScriptRoot/out/build/local-x64-release/ProcessScope.exe" -PassThru -WindowStyle ($Minimized ? 'Minimized' : 'Normal')
    while (-not $process.MainWindowHandle -and -not $process.HasExited) { Start-Sleep -Milliseconds 50; $process.Refresh() }
    if (-not $Minimized) { $null = [Look.Native]::MoveWindow($process.MainWindowHandle, $width * $i++, 0, $width, 900, $true) }
    $process
}
$env:PROTOTYPE_LOOK = $null
