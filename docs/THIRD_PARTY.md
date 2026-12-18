# Third-party sources

Provenance and licences of third-party code used by XenonFin (the project
itself is GPLv3, see `LICENSE`). Original LICENSE files are kept with the
vendored code.

## Adopted playback base (committed, M0/M1)

### jellyfin360 player source (`third_party/jellyfin360/`)

- Source: `https://github.com/hamishakl/jellyfin360`, commit
  `50d314145d20488f4877866892056795692f28b2`; original paths `src/`,
  `external/ffmpeg360/`, `tools/`, `media/`, both `.vcxproj` app projects and
  the bundled `LICENSE`. Licence: **GPLv3** (`LICENSE`); no licence decision is
  made here and no project-level LICENSE file is added.
- What was taken: the complete source tree from the read-only reference (build
  outputs excluded) as the playback base chosen in `docs/PLAYBACK_DECISION.md`.
  Its `FFPlayer.cpp`/`ffglue.c` provide threads, A/V sync, D3D YUV output and
  XAudio2; `Http.cpp`/`JellyfinApi.cpp` provide Jellyfin streaming, progress
  and resume. Its bundled FFmpeg 0.6 tree and VS2010 projects are included so
  the player can be rebuilt with XDK 21256.
- Changes made by us (keep minimal): `src/Guard.cpp` / `src/Guard.h` add
  `Guard_ExitAfter(ms)` and log `[RESULT] STOPPED - <reason>` from the watchdog
  thread; `src/player/PlayerApp.cpp` reads `autostop_ms=` from `game:\player.ini`
  and calls it, so unattended runs exit to the dashboard. No playback logic
  changed. Build verified on XDK 21256/VS2010: both apps compile; the file
  player XEX imports only `xam.xex` and `xboxkrnl.exe`.
 - XenonFin merged app patches (later, keep minimal):
   - `src/FFPlayer.cpp`: restored `m_player.Startup()` call in the merged
     `Initialize()` (registers FFmpeg demuxers, otherwise `/OPT:REF` strips
     `allformats.obj`). Added `skipSeconds` to `Open()` and a
     `volatile LONG m_skipUntilMs` fast-forward in `DemuxLoop()` using
     `fg_packet_time()`; discards demuxed packets until the seek target.
     Rationale: Jellyfin transcode streams ignore `Range` requests (HTTP 200,
     not 206), so FFmpeg cannot byte-seek them; a transcode opened at
     `StartTimeTicks` has no SPS in its Matroska header (`profile -99`) and
     never decodes. Restarting the proven from-zero stream and fast-forwarding
     demuxed packets is the only reliable seek on this engine.
   - `src/FFPlayer.h`: `Open()` gains a `skipSeconds` parameter; added
     `IsSkipping()` and `m_skipUntilMs`.
   - 2026-12-15: `src/FFPlayer.cpp/.h` stats line adds `read N MB` and a
     `Fast-forward at X of Y s` line (new `m_skipPtMs`, stats only). No
     playback logic changed. The one-time `ASPECT dest` log in
     `RenderFrame` now repeats after each aspect-mode change. Seeking itself moved to the app: server
     `StartTimeTicks` + `Open(..., timeOffset = target)` without engine seek.
   - 2026-12-15 (NXE UI): `src/Log.cpp/.h` buffer lines in memory and append
     them from a writer thread (HW thread 5) every 250 ms, plus
     `Log::Flush()` and `Log::TakeMaxIoMs()`. Reason: reopening the log per
     line on the console HDD took 100-160 ms per line while the poster disk
     cache wrote, stalling the UI thread (logged `UI STALL ... log_io_max`).
   - 2026-12-15 (playback volume): `src/FFPlayer.cpp/.h` add `SetVolume(float)`
     (`volatile float m_volume`, `m_volumeSet`); the audio thread applies a
     change with `IXAudio2Voice::SetVolume` (xaudio2.h:741) before queueing
     buffers, and re-applies it to a newly created voice. No other change.
   - 2026-12-16 (music, Live TV): `src/ffglue.c` `fg_open` accepts a stream
     with audio and no video (it used to fail with `No video in this file`).
     `src/FFPlayer.cpp/.h`: the video thread starts only when there is video;
     seeks wait only for the decoders that exist; the end of an audio-only stream
     waits until the XAudio2 voice has no queued buffers (`GetState`,
     `BuffersQueued`); `IsBuffering` does not wait for a video frame when
     there is no video; `HasVideo()` added. `src/JellyfinApi.cpp/.h`:
     `PlayRequest.liveTv` sends `AutoOpenLiveStream`; `Media.liveStreamId` is
     read from the MediaSource and sent in progress/stop reports;
     `CloseLiveStream` (POST `/LiveStreams/Close`); `TvChannel` items map to
     `channel` (subtitle = ChannelNumber); songs get the album cover as
     `parentThumb`.
   - 2026-12-15 (login page): `src/JellyfinAuth.cpp/.h` and `src/Config.cpp`
     (`AuthStore`, `game:\auth.ini`) are now used by the app unchanged
     (Login, Quick Connect Start/Poll/Finish, CheckToken).
     `src/Guard.cpp` calls `Log::Flush()` before leaving to the dashboard.
     Log format and file path are unchanged.
   - `JellyfinApi.cpp` is used unchanged by the NXE shell (`Sections`,
     `Browse`, `Children`, `Details`, `SetWatched`). Jellyfin's
     `MediaBrowser.Model/Entities/MediaStream.cs` (github.com/jellyfin/jellyfin,
     master, read 2026-12-15, GPLv2) was **read only** to confirm the
     `MediaStreams` field names (`Type`, `Codec`, `Width`, `Height`, `BitRate`,
     `RealFrameRate`, `AverageFrameRate`, `VideoRangeType`, `DisplayTitle`,
     `IsDefault`); nothing was copied.

## Vendored (committed)

### FFmpeg 0.6 for Xbox 360 (removed `third_party/ffmpeg360/`)

> Release prep: this separate copy is no longer in the tree. Every build,
> probes included, uses `third_party/jellyfin360/external/ffmpeg360/`
> (same upstream; differs only in `config.h`, `libavcodec/xb_thread.c` and
> `vcproj/external/xbthreads/pthread.h`). The notes below are history.

- Source: `https://github.com/hamishakl/jellyfin360` at commit
  `50d314145d20488f4877866892056795692f28b2`, original path
  `external/ffmpeg360/` (the FFPlay360-derived VS2010/Xbox 360 tree).
- Upstream version: `VERSION` says `0.6`; `config.h` says
  `FFMPEG_CONFIGURATION "--enable-memalign-hack --enable-w32threads --arch=x86"`
  (the Xbox tree patches this to `HAVE_PTHREADS 1`, `HAVE_W32THREADS 0`).
- License: FFmpeg's own `LICENSE`, `COPYING.LGPLv2.1`, `COPYING.LGPLv2`,
  `COPYING.LGPLv3`, `COPYING.GPLv2`, `COPYING.GPLv3` are all included
  verbatim. Effective default license is LGPL v2.1+ for the parts used.
- Vendored content: `libavutil/`, `libavcodec/`, `libavformat/`,
  `libswscale/`, the four `vcproj/libav*` build files, `vcproj/ffmpeg.sln`,
  `vcproj/external/include/msvc-compat.h`,
  `vcproj/external/xbthreads/{pthread.h,xbthreads.c}` (the only thread
  implementation used), and the root compatibility headers/license files.
  Removed after the initial copy: pthreads-win32 (`vcproj/external/pthreads`),
  zlib (`vcproj/external/zlib`), the unused `vcproj/pthreads` project and all
  build `.cache` files. The four `.vcxproj` files were edited to drop the
  `external\zlib` include paths and `zlib.lib` dependency; all libs and the
  link-test XEX were rebuilt successfully after that cleanup.
- Changes made by us: `config.h` only:
  - disabled `CONFIG_PROTOCOLS`, `CONFIG_FILE_PROTOCOL`,
    `CONFIG_HTTP_PROTOCOL` (no network protocols; custom I/O will be used),
  - disabled `CONFIG_ZLIB`, `CONFIG_ZLIB_DECODER` and `CONFIG_PNG_DECODER`
    (removes unresolved zlib `inflate*` references),
  - disabled extra demuxers/muxers not needed: MATROSKA, MPEGTS,
    MPEGTSRAW, H264 raw demuxer/muxer, MOV/MP4/MATROSKA/MPEGTS muxers,
    AAC raw demuxer.
  - Kept enabled: `CONFIG_H264_DECODER`, `CONFIG_AAC_DECODER`,
    `CONFIG_H264_PARSER`, `CONFIG_AAC_PARSER`,
    `CONFIG_H264_MP4TOANNEXB_BSF`, `CONFIG_AAC_ADTSTOASC_BSF`,
    `CONFIG_MOV_DEMUXER`, `CONFIG_H264DSP`, `HAVE_THREADS`.
- No source-code patches beyond `config.h`.

## Read-only reference clones (gitignored, not committed)

- `third_party/reference/jellyfin360`:
  `https://github.com/hamishakl/jellyfin360`, commit
  `50d314145d20488f4877866892056795692f28b2`, GPLv3 (`LICENSE`). Used to
  locate the FFmpeg tree, the VS2010 vcxproj settings and the Xbox thread
  shim. `.git` removed after recording the hash.
- `third_party/reference/ButterAndJelly`:
  `https://github.com/MrMilenko/ButterAndJelly`, commit
  `e02c9a3723e528824e2ad6d29799e41f6abf2fd3`, GPL-2.0-or-later. Used only to
  confirm the 360 has no H.264 hardware path and decodes in software with
  4 threads. `.git` removed after recording the hash.
- `third_party/reference/ffmpeg-xbox`:
  `https://github.com/Wolf3s/ffmpeg-xbox`, commit
  `dbf841a01e6addfe9b3cce8a9cc220705c5caaaf`, four FFmpeg 0.6-era variants
  (`ffmpeg`, `ffmpeg-zlib-and-pthreads-updated`, `ffmpeg-ffplay`,
  `ffmpeg-ffplay-zlib-and-pthreads-updated`). Used read-only for M0 research
  into an existing Xbox 360 FFplay/SDL player. `.git` removed after recording
  the hash. Licences differ by variant (`CONFIG_GPL` 0 or 1); see
  `docs/PLAYBACK_DECISION.md`.

## Tooling (not committed)

- `tools/ffmpeg/ffmpeg-9.1-essentials_build` from
  `https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip`,
  used only on the PC to generate synthetic test media.

## UI assets (Phase A)

### Lato font (`docs/ui_assets/fonts/`)

- Source: `https://github.com/google/fonts`, path `ofl/lato/`, files
  `Lato-Regular.ttf`, `Lato-Light.ttf`, `Lato-Bold.ttf`, `OFL.txt`.
- Licence: **SIL Open Font License 1.1** (`OFL.txt` included verbatim). No
  licence decision is made here and no project-level LICENSE file is added.
- Use: PC preview (`tools/ui_preview.ps1`) and, after offline baking, the
  console glyph atlases. No Microsoft or Netflix artwork is copied.
- Selawik (`https://github.com/microsoft/Selawik`) was evaluated but its
  public tree has UFO sources only, so it could not be baked with the tools
  on this PC; it is not vendored.
### Baked Lato glyph atlases (`docs/ui_assets/glyphs/`)

- Generated from the vendored Lato TTFs by `tools\bake_fonts.ps1` (PC only):
  `lato_{regular,light,bold}.bin`, 512x512 RGBA each, ASCII 32..255 in a
  16x16 grid of 32 px cells. `XenonFin/src/ui/glyph_atlas.h` holds advances.
- No third-party artwork or dashboard fonts are copied; output is committed so
  the console never parses a font file or decodes a PNG.
### stb_image (`third_party/stb/`)

- Source: `https://github.com/nothings/stb`, file `stb_image.h`, version 2.34,
  downloaded read-only from the public repository. Licence: **public domain**
  (header states it explicitly); no licence decision is made here and no
  project-level LICENSE file is added.
- Changes: added `stb_image_impl.cpp` with `STB_IMAGE_IMPLEMENTATION` as the
  single implementation translation unit; `image_cache.cpp` includes the
  header only. JPEG decoding is enabled through `STBI_NO_*` switches for the
  unused formats. `poster_cache.cpp` (NXE shell) includes it the same way and
  decodes on worker threads.

### stb_truetype (`third_party/stb/stb_truetype.h`)

- Source: copied unchanged from the read-only reference clone
  `third_party/reference/ButterAndJelly/third_party/stb/stb_truetype.h`
  (upstream `https://github.com/nothings/stb`, v1.26). Licence: **public
  domain / MIT** dual licence (stated at the end of the header). No licence
  decision is made here.
- Used only on the PC by `tools/fontbake/fontbake.c` (our code, force-added
  under the ignored `tools/`) to bake `.xfp` font packs: L8 atlases, glyph
  metrics, advances and kerning pairs (`stbtt_GetGlyphKernAdvance`). The
  console never parses a font file; `probes/xenonfin_player/xf_font.cpp`
  reads the pack byte by byte.

### Lato font pack (`build/fonts/lato.xfp`, generated, gitignored)

- Baked from the committed OFL Lato TTFs (`docs/ui_assets/fonts/`) by
  `tools/fontbake/bake.ps1`. The open fallback for a shareable build
  (`font_family=lato`).
## Private user-supplied assets (not committed)

- `private_assets/` and `build/private/` are gitignored. The user may place
  Microsoft Convection font files and SDK button images there for a private
  build only. Baked glyph atlases/converted icons derived from them live under
  `build/private/`.
- Convection's licence permits embedding in content only under its embedding
  restrictions; baking it into an application is not clearly covered. Treat it
  as **private use only**, record nothing from it in a shareable build, keep
  `theme.ini` `font_family`/`icon_set` switches, and fall back to OFL Lato plus
  procedural icons for any shareable build. No licence decision is made here.
- 2026-12-15 (user-approved for this local project): **Convection** TTFs from
  a user-supplied convection.zip were extracted to
  private_assets/fonts/convection/ (Conv, Convmd, Convb, Convc, Convexb,
  Convit) and baked to `build/private/fonts/convection.xfp` (Regular,
  Medium, Bold, 14-40 px). The default is `font_family=lato`; set
  `font_family=convection` in xenonfin.ini to use the private pack (falls
  back to lato.xfp when it is missing).
- 2026-12-15: Xbox 360 SDK sample button images (ArcadeSample\Content\UI\
  A/B/X/Y.png) copied to private_assets/ui/ and converted to
  `build/private/ui/btn_*.xbi` by `tools/uibake/bake_ui.ps1`; catalogue in
  docs/private/BUTTON_ASSETS.md (gitignored). Without them the shell draws
  procedural buttons. Console screenshots containing these assets are kept
  in docs/private/ui_console/ (gitignored).
- 2026-12-15: XDK **Convection Symbol** font (C:\Program Files (x86)\Microsoft
  Xbox 360 SDK\xboxfont\Convsym.ttf, Microsoft, private use only) baked to
  `build/private/fonts/convsym.xfp` for controller glyphs (LB/RB/Back/Start).
  `tools/fontbake/fontbake.c` gained a symbol-cmap path (platform 3,
  encoding 0, glyphs at 0xF000 + code point) because stb_truetype only
  accepts Unicode cmaps; stb_truetype.h itself is unchanged.
- 2026-12-15: user-supplied Xbox sphere image private_assets/ui/sphere.png
  (2000x1997) baked to a 64x64 `build/private/ui/sphere.xbi.` Private.
- Our own Phase 1.2 code reused by the NXE shell: XenonFin/src/ui/safe_rect.cpp
  and calibration_state.cpp (now also compiled into XenonFinPlayer.vcxproj).
- 2026-12-15: **XNotifyQueueUI probe** (About > X). Call shape only, no code
  copied: XeUnshackle (https://github.com/Byrom90/XeUnshackle, main branch,
  Utils.cpp, ordinal 656 in xam.xex, call XNotify(14, 0, 2, text, NULL);
  the cited commit 1bd85d2 could not be fetched) and Xenia canary
  (src/xenia/kernel/xam/xam_ui.cc, XNotifyQueueUI_entry parameter list).
  Licences of those projects not reviewed; nothing of theirs is in our tree.
- 2026-12-15: **Jellyfin server protocol** (read only, no code copied):
  https://github.com/jellyfin/jellyfin commit
  27d2979675cb06fb4a456ffd319f8ad414297892 (GPL-2.0), shallow clone in
  `third_party/reference/jellyfin-server` (`.git` removed). Used for:
  LAN discovery (`src/Jellyfin.Networking/AutoDiscoveryHost.cs:25,76`: UDP
  7359, request contains "who is JellyfinServer?", JSON reply
  `ServerDiscoveryInfo` Address/Id/Name/EndpointAddress), dashboard messages
  (`SessionManager.cs` SendMessageCommand: GeneralCommand DisplayMessage with
  Arguments Header/Text/TimeoutMs; `SessionController.cs:351`
  POST /Sessions/Capabilities; `SessionWebSocketListener.cs:26` 60 s socket
  timeout; `WebSocketConnection.cs` KeepAlive). Our client
  (`probes/xenonfin_player/server_socket.cpp`) is our own RFC 6455 code.
- 2026-12-15: **jellyfin-web** (read only, no code copied):
  https://github.com/jellyfin/jellyfin-web commit
  5eafe577a6113cdb46c7f030af9d6a020b3cc46f (GPL-2.0), sparse shallow clone of
  `src` in `third_party/reference/jellyfin-web` (`.git` removed).
  `src/apps/dashboard/features/devices/components/DeviceCard.tsx`: Send
  message shows only when `device.ServerId && device.SupportsRemoteControl`,
  so XenonFin posts `supportsMediaControl=true`.
