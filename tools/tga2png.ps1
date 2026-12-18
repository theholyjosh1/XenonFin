# Convert uncompressed 32-bit TGA files to PNG for review/comparison.
[CmdletBinding()]
param([string]$InDir = 'tools\console_shots', [string]$OutDir = 'tools\console_shots\png')
Add-Type -AssemblyName System.Drawing
$repo = Split-Path -Parent $PSScriptRoot
Set-Location $repo
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
foreach ($f in Get-ChildItem $InDir -Filter *.tga) {
    $bytes = [System.IO.File]::ReadAllBytes($f.FullName)
    if ($bytes.Length -lt 18) { continue }
    $w = [int]$bytes[12] + ([int]$bytes[13] -shl 8)
    $h = [int]$bytes[14] + ([int]$bytes[15] -shl 8)
    $bpp = [int]$bytes[16]
    if ($bpp -ne 32) { Write-Host "skip $($f.Name) bpp=$bpp"; continue }
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $data = $bmp.LockBits((New-Object System.Drawing.Rectangle(0,0,$w,$h)),
                          [System.Drawing.Imaging.ImageLockMode]::WriteOnly,
                          [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $row = New-Object byte[] ($w * 4)
    for ($y = 0; $y -lt $h; ++$y) {
        [Array]::Copy($bytes, 18 + $y * $w * 4, $row, 0, $w * 4)
        [System.Runtime.InteropServices.Marshal]::Copy($row, 0,
            [IntPtr]::Add($data.Scan0, $y * $data.Stride), $w * 4)
    }
    $bmp.UnlockBits($data)
    $out = Join-Path $OutDir ($f.BaseName + '.png')
    $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Host "wrote $out ${w}x${h}"
}
