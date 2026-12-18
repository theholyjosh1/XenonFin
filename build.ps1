# XenonFin build helper. Run from anywhere:
#   powershell -ExecutionPolicy Bypass -File .\build.ps1 -Configuration Release

[CmdletBinding()]
param(
    [ValidateSet('Debug','Release','Release_LTCG','Profile','Profile_FastCap','CodeAnalysis')]
    [string]$Configuration = 'Release',

    [string]$Platform = 'Xbox 360'
)

$ErrorActionPreference = 'Stop'

$msbuild = Join-Path $env:WINDIR 'Microsoft.NET\Framework\v4.0.30319\MSBuild.exe'
if (-not (Test-Path $msbuild)) {
    throw "MSBuild 4.0 not found at $msbuild"
}

$solution = Join-Path $PSScriptRoot 'XenonFin.sln'
if (-not (Test-Path $solution)) {
    throw "Solution not found at $solution"
}

Write-Host "Building $Configuration|$Platform ..."
& $msbuild $solution "/p:Configuration=$Configuration" "/p:Platform=$Platform" /v:minimal /nologo
if ($LASTEXITCODE -ne 0) {
    throw "MSBuild failed with exit code $LASTEXITCODE"
}

$xex = Join-Path $PSScriptRoot "XenonFin\$Configuration\XenonFin.xex"
if (Test-Path $xex) {
    Write-Host ("Built: {0} ({1:N0} bytes)" -f $xex, (Get-Item $xex).Length)
} else {
    throw "Build reported success but $xex is missing"
}

# A stray xbdm.xex SYSTEM IMPORT once made the generic "game couldn't start"
# error on the console (the loader cannot resolve that debug module). Reject
# any XEX meant for the console that imports anything other than xam/xboxkrnl.
$imagexex = Join-Path $env:XEDK 'bin\win32\imagexex.exe'
if (-not (Test-Path $imagexex)) {
    $imagexex = 'C:\Program Files (x86)\Microsoft Xbox 360 SDK\bin\win32\imagexex.exe'
}
if (-not (Test-Path $imagexex)) {
    throw "imagexex.exe not found; cannot verify XEX system imports"
}

function Assert-XexSystemImports {
    param([string]$Path)
    if (-not (Test-Path $Path)) { return }
    # imagexex writes its banner to stderr; with ErrorActionPreference=Stop
    # PowerShell would treat that as a terminating error.
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'SilentlyContinue'
    $dump = (& $imagexex /DUMP $Path 2>$null | Out-String)
    $ErrorActionPreference = $previous
    $lines = $dump -split "`r?`n"
    $inside = $false
    $bad = @()
    foreach ($line in $lines) {
        if ($line -match 'SYSTEM IMPORT LIBRARIES') { $inside = $true; continue }
        if ($inside) {
            if ($line -match '^\s*$') { break }
            if ($line -match '^\s+(\S+\.(xex|exe))') {
                $name = $Matches[1].ToLowerInvariant()
                if ($name -ne 'xam.xex' -and $name -ne 'xboxkrnl.exe') {
                    $bad += $name
                }
            }
        }
    }
    if ($bad.Count -gt 0) {
        throw ("XEX {0} imports disallowed system modules: {1}" -f $Path, ($bad -join ', '))
    }
    Write-Host ("Import check OK: {0}" -f $Path)
}

$consoleXexs = @(
    $xex,
    (Join-Path $PSScriptRoot 'tools\phase21\net_a.xex'),
    (Join-Path $PSScriptRoot 'tools\phase21\net_b.xex'),
    (Join-Path $PSScriptRoot 'tools\phase21\net_c.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\phase3.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\xav_test.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\ffmpeg_linktest.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\decode_test.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\play_video.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\play_av.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\play_av_s1.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\play_av_s2.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\play_av_s2b.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\play_av_s3.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\devloader.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\XenonFinPlayer.xex'),
    (Join-Path $PSScriptRoot 'tools\phase3\XenonFin_NOUI.xex')
)
foreach ($candidate in $consoleXexs) {
    Assert-XexSystemImports -Path $candidate
}
