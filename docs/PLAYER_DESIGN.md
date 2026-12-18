# XenonFin player design (Phase 3 playback)

Scope: local-file video (P1), audio and A/V sync (P2), Jellyfin HTTP streaming
(P3), integration and navigation (P4). Design written before coding. All XDK
facts below are cited to the installed SDK (XDK 17559-era headers/samples).

## Threads and hardware-thread assignment

`XSetThreadProcessor(HANDLE, DWORD)` is declared in `include/xbox/xbox.h:476-482`
and returns `DWORD`, with `-1` on failure (`Source/Samples/System/MultiCoreCollision/Scheduler.cpp:26`).
The kernel does not migrate threads: a new thread inherits its creator's
processor and the only way to move it is `XSetThreadProcessor`
(`Source/Samples/System/ThreadSetProcessor/SetProcessor.cpp:7-10`). There are
six virtual processors — three cores, two hardware threads each
(`SetProcessor.cpp:12-13`). The shipped `ReducingLatency` sample assigns render
to HW0, depth/colour/D3D work to HW1/HW2, game update to HW3, XAudio2 to
`XAUDIO2_DEFAULT_PROCESSOR` (HW4), and NUI/avatar work to HW5
(`Source/Samples/NaturalInput/ReducingLatency/Common.h:20-28`,
`CLatencySample.cpp:127-139`). We follow that layout:

SMT pairs are 0/1, 2/3 and 4/5 — explicitly documented at
`Source\Samples\System\ThreadSetProcessor\SetProcessor.cpp:111-116`. CPU-heavy
work therefore uses one thread per core; light threads sit on the siblings.

| Thread | Work | HW | Core | Rationale |
| --- | --- | --- | --- | --- |
| Main | D3D presentation, UI, input, once-per-second log | 0 | 0 | Render on HW0 per sample |
| Demux/decode producer | `av_read_frame`, texture upload | 1 | 0 (sibling) | Light relative to the FFmpeg workers |
| FFmpeg worker 0 | slice/frame decode | 2 | 1 | CPU-heavy, own core |
| FFmpeg worker 1 | slice/frame decode | 4 | 2 | CPU-heavy, own core |
| FFmpeg worker 2 (optional) | slice/frame decode | 5 | 2 (sibling) | Only when 3 threads configured |
| Network producer (P3) | HTTP read into ring buffer | 1 | 0 (sibling) | I/O-light |
| Audio feeder (P2) | refill XAudio2 PCM buffers | 3 | 1 (sibling) | Small, periodic |
| XAudio2 engine (P2) | XAudio2-owned mixing thread | 5 (configured) | 2 (sibling) | `XAUDIO2_DEFAULT_PROCESSOR` is `(XboxThread4|XboxThread5)` = HW4 **and** HW5 (`xaudio2.h:174-181`); HW4 is decode worker 1, so pass the single-bit mask `XboxThread5` (0x20) to `XAudio2Create` to keep the mixer off that core |
| Demux | file/HTTP reads, audio decode | 1 | 0 (sibling of render) | light I/O |
| Video decode | drains packet queue, uploads YUV | 3 | 1 (sibling of decode worker HW2) | moderate; waits on the queue most of the time |
| Audio feeder | refills XAudio2 buffers | 1 (configurable) | 0 (sibling of demux) | timing-sensitive: never shared with a heavy decode thread |

Every thread's hardware thread is logged at startup via the return value of
`XSetThreadProcessor` (xbox.h:476-482, -1 on failure). There is no
`XGetThreadProcessor`, so the assignment is tracked from our own calls.

## XAudio2 buffer memory (verified)

PCM `pAudioData` may be ordinary static/heap memory on the 360; the shipped
`XAudio2BasicStream.cpp:132-134` uses `static BYTE buffers[3][65536]`. Physical
memory (`XPhysicalAlloc(bytes, MAXULONG_PTR, 2048, PAGE_READWRITE)`) is required
only for XMA data (`XAUDIO2_BUFFER.htm:63-70`). There is no PCM alignment rule.
XAudio2 does **not** copy the data (`xaudio2_sample_basicsound.htm:82-83`); a
slot must not be overwritten until `OnBufferEnd` reports it consumed;
`IXAudio2SourceVoice_SubmitSourceBuffer.htm:89-93`,
`IXAudio2VoiceCallback_OnBufferEnd.htm:43-49`. The old feeder advanced a ring
index after `SubmitSourceBuffer` without waiting for `OnBufferEnd` — that was
wrong; the new feeder uses an `OnBufferEnd` free-bitmask and only reuses a slot
after its callback fires.

## Crash path (verified)

`SetUnhandledExceptionFilter` is process-wide on the 360 and covers threads
created later, but the filter runs on the faulting thread with a possibly
invalid stack, and system/kernel threads are outside the documented "threads
in the title" scope — a mixer-thread or GPU fault can bypass it
(`SetUnhandledExceptionFilter.htm`, `RaiseException.htm`). There is no VEH on
the 360. The filter therefore only calls `xavtest_log::CrashDirect` (fixed
stack buffers + direct `WriteFile`/`FlushFileBuffers`, no locks or allocation);
flushed `[BC]` breadcrumbs before/after every XAudio2 call and each thread's
first iteration are the primary evidence if the filter is bypassed. The CRT
can clear our filter on invalid-parameter and `/GS` failures
(`Source\crt\invarg.c:170-173`), another reason to rely on breadcrumbs.

Each `XSetThreadProcessor` call is checked and logged once. FFmpeg workers are
pinned inside `libavcodec\xb_thread.c` (the compiled shim, not `pthread.c`)
via `xb_set_decoder_processors()` from `player.ini`; the app logs both the
configured IDs and the IDs actually pinned.

## Queues and sizes

| Queue | Depth / size | Notes |
| --- | --- | --- |
| Network ring | 12 MiB default, 8-16 MiB configurable (`network_ring_mb`) | Byte ring with read/write sequence numbers; backpressure stops HTTP reads when full |
| Demux packets | 32 video / 64 audio `AVPacket`s | Demux thread produces; decode consumes; bounded by packet count |
| Decoded video frames | 4 slots (3-5 acceptable) | Each YUV420P frame ~461 KiB at 640x480; 3 plane textures per slot; never overwrite a texture the GPU may still be reading (fence/sync to be verified in P1) |
| Audio PCM | 8 buffers x 20 ms | 48 kHz stereo 16-bit: 3,840 B/buffer, ~30 KiB total |
| Log lines | existing `xlog` ring + flushed file sink | Once-per-second summaries only |

Total steady-state data memory target: ~25-30 MiB including FFmpeg codec
contexts, the 64 KiB AVIO buffer and the 192 KiB audio frame buffer. Free
memory is sampled with `GlobalMemoryStatus` (`include/xbox/winbase.h:810-815`,
`MEMORYSTATUS.dwAvailPhys` at `:244-253`) and logged once per second; the value
is logged raw and treated as a trend, since the header does not document
whether it is title-local or console-wide.

## Clocks and A/V sync

- P1: presentation clock is `GetTickCount()`; first decoded PTS defines zero.
- P2: audio is master. Clock = (samples confirmed played / sample rate) plus
  `av_offset_ms` from `player.ini`. Per video frame: if `now < target - 10 ms`
  wait; if `now > target + 40 ms` drop; otherwise present. First frame starts
  when ~100 ms of audio is buffered. Pause freezes the clock so no drift
  accumulates. Repeat the previous frame only when the next frame is more
  than one frame period early and the queue is empty.
- Sync decisions, drift measurement, pause/resume state and seek math live in
  pure C++03 files under `src/player/` with no XDK headers:
  `av_clock.*`, `sync_policy.*`, `frame_queue.*`, `seek_math.*`,
  `player_config.*`. They are driven by integer timestamps (ms / samples), so
  desktop unit tests can cover drift, jitter, stalls, pause/resume and seek
  using synthetic timestamps without a console.

## Demux/queue rule (P2 and P3)

The demux thread must **never block on a full queue of one stream**. It keeps
reading packets until every stream has enough data, and each queue is bounded
by **bytes**, not packet count: video `video_queue_mb` (8-16 MiB), audio
`audio_ring_mb` (2-4 MiB). When a stream's queue is full the demux thread
drops that stream's oldest packet and continues. Audio is decoded immediately
and written to the PCM ring, which also drops its oldest bytes instead of
waiting. A separate video decode thread drains the video packet queue and
uploads frames to the 4-slot YUV ring; if no slot is free it drops the decoded
frame, so texture backpressure cannot stall demux or audio. This is the ffplay
principle and it also applies to the P3 network ring: the HTTP producer must
never wait for the decoder to consume a full ring; it stops reading on the
configured memory cap and reports buffering, not a deadlock.

The pure `src/player/demux_policy.*` model is unit-tested with a simulated
interleave where a long run of video packets precedes the first audio packet,
a slow consumer, pause during buffering and end of stream. Its `blockOnFull`
mode reproduces the old deadlock so the test proves the new design fixes it.

## P2 audio path

The demux thread decodes audio immediately into a byte ring (target at least
`audio_target_ms` = 500 ms ahead, configurable) so video decode can never
starve it; video packets go to a bounded packet queue for the video decode
thread. An audio feeder thread refills XAudio2 source buffers from that ring
by polling `GetState` (no callback thread needed). The master clock is
`XAUDIO2_VOICE_STATE.SamplesPlayed` converted by the pure `AudioClock` in
`src/player/av_clock.*`; video frames are presented only after both the first
frame and enough PCM are ready. Pause stops the source voice and freezes the
clock; resume restarts both from the same sample count. At end of stream the
audio is allowed to drain before shutdown. `av_offset_ms` (with a D-pad
up/down 10 ms live nudge saved to `game:\player.ini` on exit) trims the video
target against the audio clock.

## Seeking

D-pad left/right changes position by `seek_step_s` (default 30 s). Seek is a
restart, not a demuxer seek: clamp target to `[0, duration)`, stop the current
HTTP body, close that socket, clear packet/frame/audio queues, issue a new
stream request with Jellyfin's start-time parameter, show a "seeking" state,
discard packets before the target and rebase the presentation clock so PTS and
the progress bar stay correct for fragmented MP4 timestamp offsets. **The
exact start-time parameter name and units must be verified in Jellyfin's
source in P3; it is not assumed here.** A graceful stop also sends the
`/Sessions/Playing/Stopped` progress call and closes the transcode.

## Shared with decode_test

Reused as-is or with small refactors: FFmpeg 0.6 registration and stream
selection, AVIO read/seek callbacks now backed by the network ring, the
`thread_count=2 / thread_type=both / skip=default` decoder settings, the
flush-at-EOS packet, the `decodeMs / mediaMs` real-time metric, the flushed
file log (`xavtest_log`/`xlog::SetFileSink`), input handling, the 640x480
renderer and SafeRect UI, and the 5x7 font. New in playback: YUV plane texture
upload and shader conversion (formats/pitch/tiling/fences verified in P1),
XAudio2 output (P2), HTTP ring and Jellyfin URL builder (P3), navigation and
progress reporting (P4).

## Build and test rules carried forward

Release only for console XEXs; Debug builds are artifacts only. Every console
XEX must pass `build.ps1`'s import guard (only `xam.xex` / `xboxkrnl.exe`).
Pure logic gets desktop tests. No credentials or tokens in source, logs,
screen or repo. Nothing is uploaded or published.
