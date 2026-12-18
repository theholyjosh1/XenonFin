# Phase 3 synthetic test media

Generated on this PC with `tools\ffmpeg\ffmpeg-9.1-essentials_build\bin\ffmpeg.exe`
(ffmpeg version `9.1-essentials_build-www.gyan.dev`). All sources are synthetic
lavfi generators; no copyrighted media and no Jellyfin credentials are stored.
Outputs live in `tools\media\` (gitignored).

Commands (run from the repo root):

```bat
set FF=tools\ffmpeg\ffmpeg-9.1-essentials_build\bin\ffmpeg.exe
set OUT=tools\media

%FF% -y -loglevel error -f lavfi -i "testsrc2=size=640x360:rate=24:duration=30" -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=30" -c:v libx264 -preset veryfast -profile:v main -level 3.1 -b:v 1800k -pix_fmt yuv420p -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags +faststart -shortest %OUT%\test_faststart.mp4

%FF% -y -loglevel error -f lavfi -i "testsrc2=size=640x360:rate=24:duration=30" -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=30" -c:v libx264 -preset veryfast -profile:v main -level 3.1 -b:v 1800k -pix_fmt yuv420p -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags frag_keyframe+empty_moov+default_base_moof -shortest %OUT%\test_frag.mp4

%FF% -y -loglevel error -f lavfi -i "testsrc2=size=640x480:rate=24:duration=30" -f lavfi -i "sine=frequency=330:sample_rate=48000:duration=30" -c:v libx264 -preset veryfast -profile:v main -level 3.1 -b:v 1800k -pix_fmt yuv420p -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags +faststart -shortest %OUT%\test_4x3.mp4

%FF% -y -loglevel error -f lavfi -i "testsrc2=size=640x360:rate=24:duration=30" -f lavfi -i "sine=frequency=330:sample_rate=48000:duration=30" -vf "noise=alls=25:allf=t+u" -c:v libx264 -preset ultrafast -profile:v main -level 3.1 -b:v 2500k -pix_fmt yuv420p -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags +faststart -shortest %OUT%\test_motion.mp4

%FF% -y -loglevel error -f lavfi -i "testsrc2=size=640x360:rate=24:duration=30" -f lavfi -i "sine=frequency=330:sample_rate=48000:duration=30" -c:v wmv2 -b:v 1800k -c:a wmav2 -b:a 128k -ac 2 -ar 48000 -shortest %OUT%\test_control.wmv
```

Resulting sizes:

| File | Bytes |
| --- | ---: |
| `test_faststart.mp4` | 7,112,525 |
| `test_frag.mp4` | 7,107,513 |
| `test_4x3.mp4` | 7,194,157 |
| `test_motion.mp4` | 10,277,242 |
| `test_control.wmv` | 7,473,075 |

## Additional clips for decode_test and conservative XAV variants

Generated with the same ffmpeg 9.1 Windows build, all with AAC-LC stereo
48 kHz 128 kbps and `-pix_fmt yuv420p -shortest`:

```bat
%FF% -y -loglevel error -f lavfi -i "testsrc2=size=640x360:rate=24:duration=30" -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=30" -c:v libx264 -preset veryfast -profile:v main -level 3.1 -b:v 1800k -x264-params slices=1 -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags +faststart -shortest %OUT%\decode_a_1slice.mp4
%FF% -y -loglevel error -f lavfi -i "testsrc2=size=640x360:rate=24:duration=30" -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=30" -c:v libx264 -preset veryfast -profile:v main -level 3.1 -b:v 1800k -x264-params slices=4 -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags +faststart -shortest %OUT%\decode_b_4slices.mp4
%FF% -y -loglevel error -f lavfi -i "testsrc2=size=640x360:rate=24:duration=30" -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=30" -c:v libx264 -preset veryfast -profile:v baseline -level 3.0 -bf 0 -refs 1 -b:v 1800k -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags +faststart -shortest %OUT%\decode_c_baseline.mp4
%FF% -y -loglevel error -f lavfi -i "testsrc2=size=640x480:rate=24:duration=30" -f lavfi -i "sine=frequency=330:sample_rate=48000:duration=30" -c:v libx264 -preset veryfast -profile:v main -level 3.1 -b:v 2000k -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags +faststart -shortest %OUT%\decode_d_4x3.mp4
%FF% -y -loglevel error -f lavfi -i "testsrc2=size=512x288:rate=24:duration=30" -f lavfi -i "sine=frequency=330:sample_rate=48000:duration=30" -c:v libx264 -preset veryfast -profile:v main -level 3.0 -b:v 1500k -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags +faststart -shortest %OUT%\decode_f_512x288.mp4
%FF% -y -loglevel error -f lavfi -i "testsrc2=size=480x360:rate=24:duration=30" -f lavfi -i "sine=frequency=330:sample_rate=48000:duration=30" -c:v libx264 -preset veryfast -profile:v baseline -level 3.0 -bf 0 -refs 1 -b:v 1500k -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags +faststart -shortest %OUT%\conservative_480x360_faststart.mp4
%FF% -y -loglevel error -f lavfi -i "testsrc2=size=480x360:rate=24:duration=30" -f lavfi -i "sine=frequency=330:sample_rate=48000:duration=30" -c:v libx264 -preset veryfast -profile:v baseline -level 3.0 -bf 0 -refs 1 -b:v 1500k -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags frag_keyframe+empty_moov+default_base_moof -shortest %OUT%\conservative_480x360_frag.mp4
```

## Real Jellyfin progressive transcode (runtime token)

`jellyfin_pilot_30mb.mp4` (31,457,280 B) was streamed from the live server
with a token obtained in memory from `POST /Users/AuthenticateByName`; the
token was never written to a file, log or the repo. Query parameters (names
verified in Jellyfin's `VideosController.cs`, not Swagger, which is disabled):
`MediaSourceId`, `VideoCodec=h264`, `AudioCodec=aac`, `AudioChannels=2`,
`MaxWidth=640`, `MaxHeight=480`, `VideoBitrate=2000000`,
`AudioBitrate=128000`, `Static=false`,
`AllowVideoStreamCopy=false`, `AllowAudioStreamCopy=false`,
`SubtitleStreamIndex=-1`, `api_key=<runtime token>`.
Variants `Profile=baseline`, `Profile=baseline&Level=3.0` and
`Profile=baseline&Level=3.0&MaxRefFrames=1` all returned HTTP 200
`video/mp4` from the live server.

## P2 sync and five-minute clips

Generated with the same ffmpeg 9.1 Windows build. Both are gitignored media
in `tools\media\`.

`sync_test.mp4` — 640x480, 24 fps, 60 s. A full-frame white flash on one
frame at `t = 0, 1, 2, ...` and a 1 kHz beep for the first 50 ms of each
second, so A/V offset can be judged by eye and ear (`volumedetect` confirms
-3.5 dB in the beep and -91 dB between beeps):

```bat
%FF% -y -loglevel error -f lavfi -i "color=c=black:s=640x480:r=24:d=60,drawbox=x=0:y=0:w=640:h=480:color=white:t=fill:enable='lt(mod(t\,1)\,0.04167)'" -f lavfi -i "sine=frequency=1000:sample_rate=48000:duration=60,aeval=exprs='if(lt(mod(t\,1)\,0.05)\,0.7\,0)'" -c:v libx264 -preset veryfast -profile:v main -level 3.0 -b:v 2000000 -pix_fmt yuv420p -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags +faststart -shortest %OUT%\sync_test.mp4
```

`pilot_5min.mp4` — 300 s (5:00), same video/audio settings as the Pilot
transcode, made by looping the real clip five times and re-encoding so
timestamps stay monotonic:

```bat
%FF% -y -loglevel error -stream_loop 4 -i %OUT%\jellyfin_pilot_30mb.mp4 -t 300 -c:v libx264 -preset veryfast -profile:v main -level 3.0 -b:v 2000000 -pix_fmt yuv420p -c:a aac -b:a 128k -ac 2 -ar 48000 -movflags +faststart %OUT%\pilot_5min.mp4
```

Resulting sizes: `sync_test.mp4` 211,193 B; `pilot_5min.mp4` 80,510,922 B
(300.008 s).

## Local HTTP server for T3

```bat
powershell -ExecutionPolicy Bypass -File tools\serve_media.ps1
```

Serves `tools\media\` on `http://0.0.0.0:8123/`. Use
`http://192.0.2.20:8123/test_frag.mp4` in `game:\xavtest.ini`
(the PC also has 192.0.2.21 on WiFi). Stop with Ctrl+C.

## Copies for the console (Xbox 360 Neighborhood)

Put these in the same folder as `xav_test.xex`:

- `xav_test.xex`
- `xavtest.ini` (copy/rename `probes\xavtest\xavtest.ini.example`)
- `test_control.wmv`
- `test_faststart.mp4`
- `test_frag.mp4`
- `test_4x3.mp4`
- `test_motion.mp4`

T4/T5 need `game:\jellyfin.ini` with working credentials; the token is fetched
at runtime and held in memory only.
