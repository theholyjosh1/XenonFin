# Reference-code study (read-only, Part R)

Sources: local read-only clones in `third_party/reference/`. Both are
gitignored and recorded in `docs/THIRD_PARTY.md`. No code was copied verbatim;
the ideas below are re-implemented in C++03/VS2010 style. All paths are
relative to the repo root.

Caveats found in the references themselves: `jellyfin360/README.md:12-17`
says the console build was never compiled; `ButterAndJelly/src/platform/xenon/
platform_xenon.cpp:3-7` says none of its Xenon host layer ran on a console,
although `ButterAndJelly/README.md:20-25` shows hardware captures. Treat both
as source-verified, not hardware-verified.

## 1. jellyfin360 (GPLv3, XDK 21256 + VS2010, same FFmpeg)

### Audio output
- XAudio2, engine on **HW5**: `src/FFPlayer.cpp:156`
  `XAudio2Create( &m_xaudio, 0, XboxThread5 )` (mask `0x20`, `xaudio2.h:179`).
- Mastering voice immediately after (`:158`), all defaults. Source voice is
  created **lazily on first PCM** (`:829-841`) and recreated when rate/channels
  change; `WAVE_FORMAT_PCM`, 16-bit, `nBlockAlign = channels*2`,
  `MaxFrequencyRatio = 2.0f`, **no callback** (`:841`).
- Pool: **12 buffers** of up to 384,000 bytes (2 s) at `src/FFPlayer.h:157`;
  decode scratch 768,000 bytes at `src/FFPlayer.cpp:15`.
- Top-up is **polling, not callbacks**: `src/FFPlayer.cpp:854-864` —
  `GetState(&st)` in a loop with `Sleep(5)` until
  `st.BuffersQueued < AUDIO_BUFFERS - 2` (i.e. at most 10 queued, leaving two
  spare slots). It then copies into the rotating vector and submits
  (`:868-876`, `:929`). Buffers carry no `pContext`, no END_OF_STREAM.
- Preroll: before first audio it waits up to 2 s for 3 of 4 frame slots
  (`:878-893`), anchors `m_samplesAtBase`/`m_audioBasePts` at `:897-899`,
  pads a late-starting soundtrack with a zero buffer loop (`:901-927`), then
  submits and `Start(0)` (`:929-935`).
- PCM is FFmpeg native S16 copied with `memcpy` — **no byte swap anywhere**
  (`src/ffglue.c:368-390`, `src/FFPlayer.cpp:870-871`). On big-endian Xenon
  both decoder and XAudio2 use native order. This confirms our
  `pcm_byteswap=0` default.
- Pause = `Stop(0)`/Start(0) (`:1024-1042`); with audio the clock freezes
  naturally because `SamplesPlayed` stops. No END_OF_STREAM handling on the
  voice; audio EOF is effectively ignored (`:802-805`) — a caveat, not a model.

**What S2 got wrong:** we submitted **one buffer per loop** and emitted four
flushed breadcrumbs per iteration, producing ~10 buffers/s instead of the
~50/s needed for 20 ms buffers, so the queue never reached its target.
jellyfin360 fills the queue to `N-2` in a tight polling loop. We now do the
same (top up as many buffers as needed each iteration, no per-iteration
breadcrumbs, breadcrumbs only for the first N calls and state changes).

### A/V sync
- Master clock = XAudio2 `SamplesPlayed`: `src/FFPlayer.cpp:939-954`, with
  `Clock() == -1` until audio starts so video waits for sound.
- Late tolerance 5 ms for "due" (`:1120`); duplicate due frames are dropped
  (`:1123-1132`); catch-up levels 40 ms / 250 ms skip deblocking/B-frames
  (`:736-749`), freeze avoidance at 500 ms (`:750-755`).
- No frame repetition; if no frame is due, the existing three textures keep
  being drawn (`:1146-1147`). We implement the same "keep last frame" rule.

### Threading and ownership
- Threads: demux (CPU 1), video (CPU 2), audio (CPU 1), XAudio2 engine HW5
  (`src/FFPlayer.cpp:18-21`, `:94-100`, `:156`); main render CPU 0. Helpers
  use 256 KB stacks, CREATE_SUSPENDED, `XSetThreadProcessor`, ResumeThread.
- FFmpeg frame workers: 4 threads, `FF_THREAD_FRAME`, pinned by the compiled
  `xb_thread.c` shim (`external/ffmpeg360/libavcodec/xb_thread.c:40-44,273,764`).
- Packet ownership: `av_mallocz` + `av_dup_packet` on read
  (`src/ffglue.c:261-278`), freed by the consuming thread
  (`src/FFPlayer.cpp:700,808,675-677`).
- No `av_lockmgr_register`; safety comes from opening decoders only on the
  demux thread and closing them only after joining all player threads
  (`src/FFPlayer.cpp:260-285,449`). **This is the rule that would have
  prevented our heap corruption**: concurrent open/close or freeing packets
  from two threads is undefined in FFmpeg 0.6 without a lock manager.
- Watchdog thread returns to dashboard after 30 s without a heartbeat
  (`src/Guard.cpp:11,33-41`).

### Loop pacing and logging
- `EndFrame`: `if (elapsed < 13) Sleep(13 - elapsed); Present()`
  (`src/main.cpp:1024-1036`) so Present does not starve HW0's sibling.
- No per-frame logging. Player stats every 5 s (`src/FFPlayer.cpp:1013-1021`),
  server progress every 10 s (`src/main.cpp:993-997`). `Log::Write` reopens
  the file per line (`src/Log.cpp:24-49`).

### Pause / seek / resume, Jellyfin, UI
- Seeking transcodes **restarts** playback with a new `StartTimeTicks`
  (`src/main.cpp:883-889,782-810`); direct play seeks locally. HTTP byte-range
  resume at `src/Http.cpp:481-489`.
- Progress: `/Sessions/Playing`, `/Progress` every 10 s, `/Stopped`
  (`src/JellyfinApi.cpp:582-597`), `PositionTicks = seconds*10000000`.
- UI: 1280x720 device, 10% safe area (`src/App.cpp:10-22,49-53`); bitmap-font
  atlases (`src/Font.cpp:59-64,144-184`); video uses three `D3DFMT_LIN_L8`
  textures with BT.601/709 matrices (`src/FFPlayer.cpp:23-49,1063-1079`).

## 2. ButterAndJelly (GPL-2.0-or-later, SDL2x360 / modern C++)

### Audio output
- Application-facing API is SDL queued audio, **not raw XAudio2**:
  `SDL_OpenAudioDevice`, `SDL_QueueAudio`, `SDL_GetQueuedAudioSize`,
  `SDL_PauseAudioDevice` (`src/core/audio_output.cpp:19-45,63,72,82,89`).
  On Xbox 360 SDL's backend is XAudio2
  (`third_party/SDL2x360/.../SDL_config_xbox_360.h:88-89`,
  `src/audio/xaudio2/SDL_xaudio2.c:471-479`).
- Spec: 2048-sample fragment, `want.callback = nullptr`, device opened
  **paused** (`audio_output.cpp:19-45`) so pre-roll does not run audio ahead
  of the first picture. Unpaused exactly once at first displayed frame
  (`src/core/player.cpp:600-605`).
- XAudio2 side: `XAudio2Create` (`:295`), `CreateMasteringVoice` with
  `XAUDIO2_DEFAULT_CHANNELS` (`:364-381`), source voice with
  `XAUDIO2_VOICE_NOSRC | XAUDIO2_VOICE_NOPITCH` (`:407-410`), and a **two-buffer
  ping-pong** (`:355-362`, `:204-209`). Completion callback only posts a
  semaphore (`:155-161`); the SDL mixer thread blocks on it (`:222-228`).
- `AUDIO_S16SYS` is MSB on this big-endian target
  (`SDL_audio.h:123-130`, `SDL_config_xbox_360.h:10`), and the patched
  backend explicitly accepts MSB formats because XAudio2 takes native order;
  the stock SDL path byte-swapped and produced static
  (`SDL_xaudio2.c:331-340`). Again: no app-side swap.
- Clock is `playedSeconds = (queuedBytes - SDL_GetQueuedAudioSize()) /
  (bytesPerFrame * sampleRate)` (`audio_output.cpp:68-77`) — device
  consumption, not a timer.

### A/V sync
- Audio master (`src/core/audio_output.h:3-7`), anchored at the first audio
  sample with a valid PTS (`src/core/player.cpp:448-457`). Presentation math
  at `:614-649` (90 kHz timescale).
- Drop rule: consume every frame whose PTS has passed, keep the last, count
  the rest dropped (`player.cpp:651-672`). **No repetition** — if none due,
  the previous frame stays on screen (`:668`).
- Pre-roll waits for 8 frames (`kMinFramesBeforeStart`, `player.cpp:27,592-594`).

### Threading and ownership
- Main, WorkerPool×3, `bj-download`, `bj-decode`, SDL mixer (time-critical),
  XAudio2 engine, FFmpeg frame workers ×4, NV12 converter workers
  (`src/core/player.cpp:88-91`, `src/core/worker.h:16-20`,
  `src/core/thread.h:16-21`, `src/core/features.h:17-21`).
- 256 KiB stacks via `SDL_CreateThreadWithStackSize`
  (`src/core/thread.h:34-36`, `src/core/thread.cpp:49-54`), `SDLCALL` boundary
  because OXDK defaults to stdcall (`thread.cpp:35-45`).
- Strict ownership: borrowed `Nv12View` valid only inside a callback
  (`src/core/video_frame.h:22-36`); retired frames pooled, so the allocator
  stops being called after warm-up (`src/core/player.h:140-142`);
  copy made **outside** the lock (`src/core/player.cpp:559-562`); both decode
  threads joined before shared objects are destroyed (`:131-172`).
- No 64-bit atomics on this 32-bit PPC: `std::atomic<int64_t>` does not link,
  so the audio PTS anchor is guarded by a mutex (`src/core/player.h:169-174`).
  This is exactly the class of ABI mismatch that can corrupt a heap.

### Loop pacing and logging
- `while (app.frame())`, Present vsync-paced (`src/main.cpp:166-167,224-226`);
  diagnostics gated to 2 s (`src/ui/app.cpp:1927`), Log reopens per line
  (`src/core/log.cpp:44-71`).

### Recommendation
- The most transferable ideas are: fill the voice queue to a byte/duration
  target rather than one buffer per loop; keep two spare buffer slots;
  open/close codecs on one thread; never free or overwrite memory another
  thread may still own; avoid 64-bit atomics on PPC; pre-roll before starting
  audio; keep the last frame on screen rather than repeating; log at 1-2 Hz.
- Its SDL/XAudio2 backend and modern C++ are not worth porting as code; its
  *discipline* is.

## 3. What we adopt, re-implement, or ignore

| Item | Decision | Reason |
| --- | --- | --- |
| Poll `GetState` and top up to a duration target, with spare slots | **Adopt** | jellyfin360 `FFPlayer.cpp:854-871`; directly fixes S2's Morse beeps |
| `XAudio2Create(&engine,0,XboxThread5)`, master before source, no callback | **Adopt** | `FFPlayer.cpp:156-158,841`; matches the XDK sample |
| Framed PCM pool, no per-buffer callback | **Adopt (re-implemented as static arrays + streaming indexes)** | `FFPlayer.h:157`; our callback mode remains for A/B comparison |
| Native-endian S16, no PCM byte swap by default | **Adopt** | XDK endianness doc + both references; `pcm_byteswap=1` kept as user toggle |
| Audio clock from `SamplesPlayed`, freeze on pause | **Adopt** | `FFPlayer.cpp:947-949`, `player.cpp:629-632` |
| Pre-roll gate (frame + audio target) | **Adopt (our gate is frame + 500 ms)** | `FFPlayer.cpp:878-893`, `player.cpp:592-605` |
| Drop late frames; keep last frame if none due | **Adopt** | `player.cpp:651-672`, `FFPlayer.cpp:1120-1132` |
| Codec open on one thread, close after join; no `av_lockmgr_register` | **Adopt** | `FFPlayer.cpp:260-285,449`; fixes the prior heap corruption |
| FFmpeg frame workers (native threads) | **Adopt (already in P1/S1)** | `xb_thread.c:759-769`; FFmpeg owns them |
| SDL audio backend / ping-pong driver | **Ignore** | We use XAudio2 directly, same toolchain as jellyfin360 |
| Modern C++ thread/queue classes | **Ignore** | C++03/VS2010 required; re-implement the ideas only |
| HLS playlist segments, HTTP byte ranges, watchdog, poster cache | **Ignore for now** | P3/P4 territory, not S2b/S3 |

Licences: jellyfin360 GPLv3, ButterAndJelly GPL-2.0-or-later; both already
recorded with commit hashes in `docs/THIRD_PARTY.md`. No source was copied;
the new code is our own C++03 implementation of the documented techniques.
