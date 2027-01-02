Add-Type -AssemblyName System.Drawing.Common
$dir = "$PSScriptRoot/out/rows/pics"
$sheet = [Drawing.Bitmap]::new(1000, 660); $g = [Drawing.Graphics]::FromImage($sheet); $g.InterpolationMode = 'NearestNeighbor'; $g.PixelOffsetMode = 'Half'
$i = 0
foreach ($name in 'keyboard-dark-B', 'keyboard-dark-C', 'narrow-light-B', 'narrow-light-C') {
    $p = [Drawing.Image]::FromFile("$dir/$name.bmp"); $y = if ($name -match 'dark') { 275 } else { 92 }
    $g.DrawImage($p, [Drawing.Rectangle]::new(0, $i * 165, 1000, 160), 5, $y, 250, 40, 'Pixel'); $i++; $p.Dispose() }
$sheet.Save("$dir/zoom.png")
