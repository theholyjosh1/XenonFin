# bake.ps1 - build fontbake.exe (VS2010 x86 cl) and bake the UI font packs.
#   build\private\fonts\convection.xfp  Microsoft Convection - PRIVATE, never commit/share
#   build\fonts\lato.xfp                OFL Lato fallback (font_family=lato)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $repo
$sizes = '14,16,18,20,22,24,28,32,36,40'
$exe = 'tools\fontbake\fontbake.exe'
if (-not (Test-Path $exe) -or (Get-Item $exe).LastWriteTime -lt (Get-Item 'tools\fontbake\fontbake.c').LastWriteTime) {
    $vc = 'C:\Program Files (x86)\Microsoft Visual Studio 10.0\VC\vcvarsall.bat'
    cmd /c "`"$vc`" x86 >nul && cl /nologo /O2 /Fe$exe /Fotools\fontbake\ tools\fontbake\fontbake.c" | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'fontbake build failed' }
}
New-Item -ItemType Directory -Force build\private\fonts, build\fonts | Out-Null
$conv = 'private_assets\fonts\convection'
if (Test-Path "$conv\Conv.ttf") {
    & $exe build\private\fonts\convection.xfp $sizes "0:$conv\Conv.ttf" "1:$conv\Convmd.ttf" "2:$conv\Convb.ttf"
    if ($LASTEXITCODE -ne 0) { throw 'convection bake failed' }
} else { Write-Host 'Convection not present: skipping (Lato fallback only)' }
# Convection Symbol from the XDK (xboxfont\Convsym.ttf): controller and Xbox
# glyphs (LB 0x5F, RB 0x60, Back 0x3C, Start 0x3E, Xbox 0x88). PRIVATE.
$sym = 'C:\Program Files (x86)\Microsoft Xbox 360 SDK\xboxfont\Convsym.ttf'
if (Test-Path $sym) {
    & $exe build\private\fonts\convsym.xfp '16,20,24,32' "0:$sym"
    if ($LASTEXITCODE -ne 0) { throw 'convsym bake failed' }
}
$lato = 'docs\ui_assets\fonts'
& $exe build\fonts\lato.xfp $sizes "0:$lato\Lato-Regular.ttf" "1:$lato\Lato-Regular.ttf" "2:$lato\Lato-Bold.ttf"
if ($LASTEXITCODE -ne 0) { throw 'lato bake failed' }
