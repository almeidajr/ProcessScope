# PROTOTYPE. Takes the pictures in 12 short parts, and puts the four looks of each state into one (1 2 above 3 4).
$ErrorActionPreference = 'Stop'
$dir = "$PSScriptRoot/out/look"; $null = New-Item -ItemType Directory -Force $dir; Remove-Item "$dir/*"
$exe = "$PSScriptRoot/out/build/local-x64-release/tests/ProcessScopeTests.exe"
$parts = foreach ($mode in 'light', 'dark', 'contrast') { 1..4 | ForEach-Object { "$mode-$_" } }
$parts | ForEach-Object -ThrottleLimit 6 -Parallel {
    Set-Location $using:dir
    $text = cmd /c "set PROTOTYPE_PART=$_&& `"$using:exe`" --gtest_also_run_disabled_tests --gtest_filter=prototype_look.DISABLED_pictures 2>&1"
    if ($LASTEXITCODE) { "FAILED $_"; $text | Select-String DEATH, Failure }
}
Add-Type -AssemblyName System.Drawing.Common
foreach ($first in Get-ChildItem "$dir/*-1.bmp") {
    $name = $first.BaseName -replace '-1$'
    $images = 1..4 | ForEach-Object { [Drawing.Image]::FromFile("$dir/$name-$_.bmp") }
    [int]$w = ($images.Width | Measure-Object -Maximum).Maximum; [int]$h = ($images.Height | Measure-Object -Maximum).Maximum
    $sheet = [Drawing.Bitmap]::new($w * 2 + 8, $h * 2 + 8); $canvas = [Drawing.Graphics]::FromImage($sheet); $canvas.Clear([Drawing.Color]::Magenta)
    foreach ($i in 0..3) { $canvas.DrawImage($images[$i], ($i % 2) * ($w + 8), [int][Math]::Floor($i / 2) * ($h + 8), $images[$i].Width, $images[$i].Height) }
    $sheet.Save("$dir/$name.png"); $canvas.Dispose(); $sheet.Dispose(); $images | ForEach-Object Dispose
}
