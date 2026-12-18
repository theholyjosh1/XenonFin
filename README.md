# XenonFin

[![Release](https://img.shields.io/github/v/release/theholyjosh1/XenonFin?label=release)](https://github.com/theholyjosh1/XenonFin/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/theholyjosh1/XenonFin/total)](https://github.com/theholyjosh1/XenonFin/releases)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue.svg)](LICENSE)
![Platform: Xbox 360](https://img.shields.io/badge/platform-Xbox%20360%20%28RGH%2FJTAG%29-107C10)
[![Jellyfin 10.9+](https://img.shields.io/badge/Jellyfin-10.9%2B-AA5CC3)](https://jellyfin.org)
![Language: C++](https://img.shields.io/badge/language-C%2B%2B-00599C)

A [Jellyfin](https://jellyfin.org) client for modded (RGH/JTAG) Xbox 360
consoles, with a dashboard-style interface at 640x480 (4:3). Browse your
libraries with the controller or the media remote, resume where you left off,
and play video on the console; your Jellyfin server converts anything the
console cannot decode to H.264/AAC.

XenonFin is built on [jellyfin360](https://github.com/hamishakl/jellyfin360)
(GPLv3) and its FFmpeg 0.6 player for Xbox 360. It is not affiliated with
Microsoft or the Jellyfin project.

**Status: early, tested on one console and one server.** Expect rough edges.

## Features

- Sign in on the console: server address (or LAN discovery), user name and
  password, or **Quick Connect** (approve the code from any Jellyfin app).
- Home rows: Continue Watching, libraries, series, seasons, episodes, movie
  details; audio and subtitle choice before playback.
- Playback through a server transcode: resume, seek, pause, volume, display
  modes (letterbox / stretch / zoom), playback reporting to the dashboard.
- Optional Live TV and Music rows (Options > Library Options).
- Dashboard support: Send message shows an Xbox pop-up; Pause / Play / Stop
  from the dashboard control the console.
- If the server rejects the saved sign-in (expired or revoked), the login
  page opens again.

## Requirements

- An Xbox 360 that can run unsigned code (RGH/JTAG) and a launcher such as
  Aurora, FreeStyle Dash or XeXMenu.
- Jellyfin **10.9 or newer**, reachable over plain `http://` on your local
  network, with transcoding working (the console asks for H.264/AAC).
- To build: Visual Studio 2010 and the Xbox 360 SDK (XDK). The SDK is not
  included and is not redistributable.

## Install

1. Download the release zip (or build it yourself, below) and copy its
   `XenonFin` folder to the console, for example `Hdd1:\Apps\XenonFin`.
   It holds `default.xex` (the dashboard-style UI), `XenonFin_NOUI.xex`
   (a plain text interface), `lato.xfp` and three `lato_*_l8.bin` font files.
2. Start `default.xex`. The login page asks for your server and account.
   Optionally copy `jellyfin.ini.example` to `jellyfin.ini` in the same
   folder and fill it in to skip the login page.

To build the same files yourself, copy
`third_party\jellyfin360\build\Release\default.xex` and
`XenonFin_NOUI.xex`, `build\fonts\lato.xfp` (from
`tools\fontbake\bake.ps1`) and `docs\ui_assets\glyphs\lato_*_l8.bin`.

XenonFin writes `auth.ini` (sign-in token), `jellyfin.ini`, `xenonfin.ini`
(options) and `xenonfin.log` next to the XEX. Delete `auth.ini` to forget
the sign-in.

## Controls

- **A** select / play, **B** back, **Y** play from a list, **X** login page
  from the signed-out screen.
- In playback: **Start** opens the controls row, **B** closes it / hides the
  bar / stops, **D-pad left/right** seek, **up/down** volume, **Y** display
  mode, **X** stats line.

## Building

```powershell
# UI font pack (Lato, SIL Open Font License)
powershell -ExecutionPolicy Bypass -File tools\fontbake\bake.ps1
# Main XEX
& "C:\Windows\Microsoft.NET\Framework\v4.0.30319\MSBuild.exe" third_party\jellyfin360\XenonFinPlayer.vcxproj /t:Build /p:Configuration=Release /p:Platform="Xbox 360" /v:minimal
```

`third_party\jellyfin360\XenonFin_NOUI.vcxproj` builds a text-only variant.

### Private assets (optional, never shared)

`xenonfin.ini` key `font_family=convection` switches to Microsoft's
Convection font if you bake it yourself from files you own into
`build/private/` (see `tools/fontbake/bake.ps1` and
`tools/uibake/bake_ui.ps1`). The default, and the only setting for any
build you share, is `font_family=lato` with procedural button icons. See
[docs/THIRD_PARTY.md](docs/THIRD_PARTY.md).

## Licence

GPL version 3, see [LICENSE](LICENSE). jellyfin360 is GPLv3 and the bundled
FFmpeg is configured with `CONFIG_GPL`. Third-party components and their
licences are listed in [docs/THIRD_PARTY.md](docs/THIRD_PARTY.md).
