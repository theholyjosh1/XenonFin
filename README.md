# XenonFin

[![Release](https://img.shields.io/github/v/release/theholyjosh1/XenonFin?label=release)](https://github.com/theholyjosh1/XenonFin/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/theholyjosh1/XenonFin/total)](https://github.com/theholyjosh1/XenonFin/releases)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-blue.svg)](LICENSE)
![Platform: Xbox 360](https://img.shields.io/badge/platform-Xbox%20360%20%28RGH%2FJTAG%29-107C10)
[![Jellyfin 10.9+](https://img.shields.io/badge/Jellyfin-10.9%2B-AA5CC3)](https://jellyfin.org)
![Language: C++](https://img.shields.io/badge/language-C%2B%2B-00599C)

XenonFin is a jellyfin client for modded Xbox 360 consoles, that's themed to match the look of the old NXE dashboards. It is currently only built for 4:3 displays (640x480). If 16:9 support is desired, I can implement it in a future release. You can navigate the menus with either the 360 controller, or the 360 media remote. It supports video playback, music, and jellyfin's Live TV function. Your jellyfin server transcodes anything the console can't decode itself, so transcoding is **required.**

XenonFin is built on [jellyfin360](https://github.com/hamishakl/jellyfin360)
(GPLv3) and its FFmpeg 0.6 player for Xbox 360. It is not affiliated with
Microsoft or the Jellyfin project.

**Status**: Tested on one RGH console and one jellyfin server. If you have success do let me know in #1. 

## Features

- Sign in: Enter your server address, or use built-in LAN discovery (searches LAN for jellyfin servers) once entered, use username and password or Quick Connect.
- Home rows: Continue Watching, libraries, series, seasons, episodes, movie
  details, audio track and subtitle settings have to be configured in the video details page before playing.
- Resume, seek, pause, volume, display modes for 16:9 content on 4:3 display (letterbox / stretch / zoom), are all implemented.
- Optional Live TV and Music rows (Options > Library Options).
- Jellyfin dashboard support: Send message to client feature on jellyfin shows as notification popup, play, pause, stop controls from jellyfin dashboard also work.
- If the server rejects the saved sign-in (expired or revoked), the login
  page opens again.

## Requirements

- A modded 360 that can run unsigned code (launch from a launcher such as XeXMenu, Aurora, or FSD)
- Jellyfin **10.9 or newer**, exposed over plain `http://` on your local
  network, with **transcoding enabled.**
- Build with Visual Studio 2010 and the Xbox 360 SDK (XDK). The SDK is not
  included due to legal reasons. Make sure *not* to search a site that rhymes with Linternet Barchive in case you accidentally come across it.

## Install

1. Download the release zip or build it yourself and copy its
   `XenonFin` folder to the console, for example in an organised
   spot like `Hdd1:\Apps\XenonFin`. It contains `default.xex` (the default one) and`XenonFin_NOUI.xex`  (a variant with no UI) `lato.xfp` and three `lato_*_l8.bin` font files.
2. Start `default.xex`. The login page asks for your server and account.
   Optionally copy `jellyfin.ini.example` to `jellyfin.ini` in the same
   folder and fill it in to skip the login page.

To build the same files yourself, copy
`third_party\jellyfin360\build\Release\default.xex` and
`XenonFin_NOUI.xex`, `build\fonts\lato.xfp` (from
`tools\fontbake\bake.ps1`) and `docs\ui_assets\glyphs\lato_*_l8.bin`.

XenonFin writes `auth.ini` for sign-in token, `jellyfin.ini`, `xenonfin.ini`
(config) and `xenonfin.log` next to the XEX. Delete `auth.ini` to forget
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

### # AI use in this project

Claude among other models were used in this project. If you have a problem with that, then don't use it! If you want to kick up a fuss about AI slop, save it I really dont care.

## Licence

GPL version 3, see [LICENSE](LICENSE). jellyfin360 is GPLv3 and the bundled
FFmpeg is configured with `CONFIG_GPL`. Third-party components and their
licences are listed in [docs/THIRD_PARTY.md](docs/THIRD_PARTY.md).
