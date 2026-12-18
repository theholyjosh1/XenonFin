# Playback decision (M0, 2026-11-27)

Decision criteria, in order: fastest route to reliable playback; progressive
MP4 over HTTP from Jellyfin; pause, +/-30 s seek, progress and resume; lowest
risk of memory/thread problems (no new multi-threaded design of ours).

## Candidates

### A. Wolf3s/ffmpeg-xbox FFplay + SDL (read-only clone
`third_party/reference/ffmpeg-xbox`, commit `dbf841a01e6addfe9b3cce8a9cc220705c5caaaf`)
- The maintained variant is `ffmpeg-ffplay-zlib-and-pthreads-updated`: VS2010
  solution `vcproj/ffplay/ffplay.sln:2-4`, app project `vcproj/ffplay/ffplay.vcxproj:52,442`
  compiling `ffplayx360.c`; it vendors SDL/SDL_image/SDL_ttf/libpng/zlib/pthreads/ATG
  (`ffplay.sln:6-30`, `ffplay.vcxproj:291-292`).
- Xbox player source is byte-identical to the older variant's `ffplay.c`
  (SHA256 `FC3CCA…`). File choice is launch data or an SDL file browser, not a
  URL: `ffplayx360.c:4104-4109`, `tools/xbox 360/LaunchData.cpp:11-28`,
  `FileMan.cpp:31-248`; ini options are only skip frames and `xexname`
  (`ffplayx360.c:4003-4033`).
- Video: SDL D3D9 driver with linear YUV textures (`SDL_xboxvideo.c:787-919`);
  audio: SDL XAudio2 driver (`SDL_xboxaudio.c:120-140,379-386`);
  input: SDL joystick over XINPUT (`SDL_sysjoystick.c:45-104`).
- **Network is disabled** (`config.h:263 CONFIG_NETWORK 0`); HTTP protocol is
  compiled (`:941`) but `ff_network_init()` is only called under
  `CONFIG_NETWORK` (`libavformat/avio.c:116-119`). No HLS/m3u8 demuxer is
  compiled. So this reproduces the prebuilt local-file FFplay, but cannot
  stream Jellyfin without adding our own network init/source.
- Licence: effective **GPL v2+** (`config.h:232 CONFIG_GPL 1`, postproc `:270`),
  although `config.h:11` still claims LGPL 2.1+. Licence consequence must be
  recorded; no decision made here.
- Effort: medium to build/modify; high to add Jellyfin streaming and progress.

### B. jellyfin360 (read-only clone `third_party/reference/jellyfin360`,
commit `50d314145d20488f4877866892056795692f28b2`, GPLv3)
- Complete player core: `src/FFPlayer.h/.cpp` (~55 KB), `src/ffglue.c/.h`
  (~24 KB) with a custom byte-source callback boundary (`ffglue.h:11-18`).
  Own threading is already proven-shaped: demux/vide/audio threads with
  256 KB stacks and `XSetThreadProcessor` (`FFPlayer.cpp:94-100,18-21`),
  strict packet ownership (`ffglue.c:261-288`, `FFPlayer.cpp:700,808`), codec
  open on one thread and close only after joining (`:245-297`), no
  `av_lockmgr_register`. Audio master clock from `SamplesPlayed` (`:939-954`).
- Jellyfin progressive HTTP is already implemented: `PlaybackInfo` POST
  (`JellyfinApi.cpp:455-511`), direct/transcode URLs with token kept out of
  logs (`:553-558`, `Http.cpp:551-553`), XNetStartup/WSAStartup with
  `SO_XBOX_INSECURE` (`Http.cpp:12-13,119-120,213-259`), byte-range reconnect
  (`FFPlayer.cpp:315-348`), progress to `/Sessions/Playing[/Progress|/Stopped]`
  (`JellyfinApi.cpp:582-597`), resume from `PlaybackPositionTicks`
  (`JellyfinApi.cpp:106-108`, `main.cpp:817-826`), seek via restart for
  transcodes (`main.cpp:883-889`).
- Ready-made unattended hooks: `player.ini autoplay=<path>` and `keys=...`
  (`src/player/PlayerApp.cpp:791-842`) in the file-player app; `jellyfin.ini
  autoplay=<itemId>`, `testseek`, `testnav`, `benchmark`, `testcrash`,
  `testhang` (`Config.cpp:39-68`, `main.cpp:494-499,938-1009`).
- **Build verified today on XDK 21256 + VS2010**: from a scratch copy, built
  the reference FFmpeg libs (`libavutil`, `libavcodec`, `libavformat`,
  `libswscale`, `zlib`) and then both apps:
  `build/Player/Release/default.xex` 6,303,744 B and
  `build/Release/default.xex` 6,696,960 B. `imagexex /DUMP` shows only
  `xam.xex` and `xboxkrnl.exe` as SYSTEM IMPORTS, so our import guard passes.
- Caveat: the project's README says the console build was never compiled
  (`README.md:12-17`), so hardware verification is still required. Licence
  GPLv3; we reuse the ideas/code inside this project and record provenance.

### C. ButterAndJelly (read-only clone, GPL-2.0-or-later)
Working H.264+audio on this console, but modern C++/SDL2x360 and a different
toolchain (`docs/REFERENCE_NOTES.md`); its Xenon host layer itself says it was
not run on hardware (`platform_xenon.cpp:3-7`). Best used as a *design*
reference for SDL's two-buffer XAudio2 ping-pong and big-endian PCM handling,
not as a build base.

### Others (web, read-only)
Simple 360 Player (`github.com/HG-ERIK/simple360player`, GPL-3) is the upstream
of jellyfin360; Multiplex 360 adds GPU decode (much larger change); XBMC-360 is
a ~211 MB work in progress; FFplay360 mirrors are the FFmpeg-era port. None is
a better base than B for this goal.

## Recommendation (architecture c)

**Adopt jellyfin360's playback and API code as the base.** Build its file
player unchanged first (M1) to reproduce the prebuilt FFplay result, then its
Jellyfin app (M2) to get streamed playback with pause/seek/progress/resume
with no new design of ours. Do not embed it in XenonFin yet: keep it as a
separate XEX with ini-driven unattended modes until hardware proves it. For
M3, choose the lowest-risk integration after M2: either drive the same app's
existing text UI (`Browser.cpp`/`PlayerScreen.cpp`) and rename the XEX, or
hand off from XenonFin via launch data if separation is still needed. We do
**not** replace its D3D/YUV path with ours, and we do **not** reintroduce our
threaded stack. Add only minimal patches: unattended hard timeout, flushed
`[RESULT]`, and a log line count at most 1 Hz. Record all reused sources and
licence consequences in `docs/THIRD_PARTY.md`; no licence decisions here.
