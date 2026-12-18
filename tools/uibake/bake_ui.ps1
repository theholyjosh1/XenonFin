# bake_ui.ps1 - converts PRIVATE UI images (gitignored private_assets\ui\*.png,
# copied from the Xbox 360 SDK samples, see docs\private\BUTTON_ASSETS.md)
# into the console's raw format: "XBI1", u16 width, u16 height (little-endian),
# then width*height pixels as bytes A, R, G, B. Output: build\private\ui\.
# The console reads it byte by byte (nxe_ui.cpp LoadXbi), so endianness is
# explicit. Missing inputs are skipped (the app then draws procedural icons).
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$in = Join-Path $root 'private_assets\ui'
$out = Join-Path $root 'build\private\ui'
New-Item -ItemType Directory -Force $out | Out-Null
foreach ($name in 'btn_a','btn_b','btn_x','btn_y','sphere') {
    $src = Join-Path $in "$name.png"
    if (-not (Test-Path $src)) { Write-Host "skip $name (no $src)"; continue }
    $bmp = New-Object System.Drawing.Bitmap $src
    if ($bmp.Width -gt 128) {
        # Large art (the 2000 px Xbox sphere) is drawn at ~42 px: bake 64x64.
        $small = New-Object System.Drawing.Bitmap 64, 64, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $g = [System.Drawing.Graphics]::FromImage($small)
        $g.InterpolationMode = 'HighQualityBicubic'; $g.PixelOffsetMode = 'HighQuality'
        $g.DrawImage($bmp, 0, 0, 64, 64); $g.Dispose(); $bmp.Dispose(); $bmp = $small
    }
    $w = $bmp.Width; $h = $bmp.Height
    $bytes = New-Object byte[] (8 + $w * $h * 4)
    [byte[]][char[]]'XBI1' | ForEach-Object -Begin { $i = 0 } -Process { $bytes[$i++] = $_ }
    $bytes[4] = $w -band 255; $bytes[5] = $w -shr 8; $bytes[6] = $h -band 255; $bytes[7] = $h -shr 8
    $o = 8
    for ($y = 0; $y -lt $h; $y++) {
        for ($x = 0; $x -lt $w; $x++) {
            $c = $bmp.GetPixel($x, $y)
            $bytes[$o] = $c.A; $bytes[$o + 1] = $c.R; $bytes[$o + 2] = $c.G; $bytes[$o + 3] = $c.B
            $o += 4
        }
    }
    $bmp.Dispose()
    [System.IO.File]::WriteAllBytes((Join-Path $out "$name.xbi"), $bytes)
    Write-Host "$name.xbi ${w}x$h"
}
