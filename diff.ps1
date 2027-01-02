# PROTOTYPE. Where do two pictures differ?
Add-Type -AssemblyName System.Drawing.Common
$dir = "$PSScriptRoot/out/rows/pics"
function Read-Pixel($File) {
    $map = [Drawing.Bitmap]::new($File)
    $data = $map.LockBits([Drawing.Rectangle]::new(0, 0, $map.Width, $map.Height), 'ReadOnly', 'Format32bppRgb')
    $values = [int[]]::new($map.Width * $map.Height)
    [Runtime.InteropServices.Marshal]::Copy($data.Scan0, $values, 0, $values.Length)
    $map.UnlockBits($data); $width = $map.Width; $map.Dispose()
    $width, $values
}
function Compare-Picture($Name, $A, $B) {
    $width, $x = Read-Pixel "$dir/$A.bmp"; $null, $y = Read-Pixel "$dir/$B.bmp"
    $n = 0; $l = 9999; $t = 9999; $r = 0; $b2 = 0; $most = 0
    for ($i = 0; $i -lt $x.Length; $i++) {
        if (($x[$i] -bxor $y[$i]) -band 0xFFFFFF) {
            $n++; $c = $i % $width; $d = [Math]::Floor($i / $width)
            if ($c -lt $l) { $l = $c }; if ($c -gt $r) { $r = $c }; if ($d -lt $t) { $t = $d }; if ($d -gt $b2) { $b2 = $d }
            $e = [Math]::Abs((($x[$i] -shr 8) -band 255) - (($y[$i] -shr 8) -band 255)); if ($e -gt $most) { $most = $e }
        }
    }
    "${Name}: $n pixels differ by at most $most, in $l,$t to $r,$b2"
}
Compare-Picture 'steps-dark-C' 'steps-dark-C-1' 'steps-dark-C-2'
Compare-Picture 'steps-dark-A' 'steps-dark-A-1' 'steps-dark-A-2'
foreach ($name in 'focused-light', 'keyboard-dark', 'narrow-light', 'scale150-dark', 'text225-light', 'tall-light', 'unfocused-contrast', 'scrolled-light') { Compare-Picture "$name B-C" "$name-B" "$name-C" }
