# PROTOTYPE. One small PNG per picture, for the page.
Add-Type -AssemblyName System.Drawing.Common
$dir = "$PSScriptRoot/out/rows"
foreach ($file in Get-ChildItem "$dir/pics/*-[ABC].bmp" -Exclude 'steps*') {
    $p = [Drawing.Image]::FromFile($file)
    $top = if ($file.Name -match '150') { 91 } elseif ($file.Name -match '225') { 121 } else { 71 }
    $w = $p.Width - 16; $h = [Math]::Min($p.Height - $top - 8, $(if ($file.Name -match '150') { 380 } else { 260 }))
    $c = [Drawing.Bitmap]::new($w, $h); $g = [Drawing.Graphics]::FromImage($c)
    $g.DrawImage($p, [Drawing.Rectangle]::new(0, 0, $w, $h), 8, $top, $w, $h, 'Pixel')
    $c.Save("$dir/page/p/$($file.BaseName).png"); $g.Dispose(); $c.Dispose(); $p.Dispose()
}
