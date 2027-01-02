# PROTOTYPE. Turns the pictures into PNG, and stacks A, B and C of each state.
param([string]$Dir = "$PSScriptRoot/out/rows/pics")
Add-Type -AssemblyName System.Drawing.Common
foreach ($first in Get-ChildItem "$Dir/*-A.bmp" -Exclude "steps*") {
    $name = $first.BaseName -replace '-A$'
    $images = 'A', 'B', 'C' | ForEach-Object { [Drawing.Image]::FromFile("$Dir/$name-$_.bmp") }
    $top = if ($name -match '150') { 115 } elseif ($name -match '225') { 120 } else { 72 }
    $width = $images[0].Width - 16
    $height = [Math]::Min($images[0].Height - $top - 8, 340)
    $sheet = [Drawing.Bitmap]::new($width, ($height + 4) * 3)
    $canvas = [Drawing.Graphics]::FromImage($sheet)
    $canvas.Clear([Drawing.Color]::Magenta)
    foreach ($i in 0..2) {
        $canvas.DrawImage($images[$i], [Drawing.Rectangle]::new(0, $i * ($height + 4), $width, $height), 8, $top, $width, $height, 'Pixel')
    }
    $sheet.Save("$Dir/$name.png", [Drawing.Imaging.ImageFormat]::Png)
    $canvas.Dispose(); $sheet.Dispose(); $images | ForEach-Object Dispose
}
