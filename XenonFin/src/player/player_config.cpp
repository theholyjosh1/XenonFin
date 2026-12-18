// player_config.cpp - see player_config.h. Pure C++03, unit-tested on desktop.
#include "player_config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace player_config
{
    namespace
    {
        void Copy(char* dst, int size, const char* src)
        {
            if (size <= 0) return;
            int i = 0;
            for (; src[i] != '\0' && i < size - 1; ++i) dst[i] = src[i];
            dst[i] = '\0';
        }

        bool EqualKey(const char* a, const char* b)
        {
            for (; *a != '\0' && *b != '\0'; ++a, ++b)
            {
                if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
                    return false;
            }
            return *a == '\0' && *b == '\0';
        }

        int Clamp(int value, int low, int high)
        {
            if (value < low) return low;
            if (value > high) return high;
            return value;
        }

        // Returns a pointer to the first non-space character, and strips
        // optional quotes plus trailing spaces in place.
        char* TrimValue(char* value)
        {
            while (*value == ' ' || *value == '\t' || *value == '\r') ++value;
            size_t n = strlen(value);
            while (n > 0 && (value[n-1] == ' ' || value[n-1] == '\t' ||
                             value[n-1] == '\r' || value[n-1] == '\n'))
                value[--n] = '\0';
            if (n >= 2 && ((value[0] == '"' && value[n-1] == '"') ||
                           (value[0] == '\'' && value[n-1] == '\'')))
            {
                value[n-1] = '\0';
                ++value;
            }
            return value;
        }

        bool ParseHwList(const char* text, int* out, int count)
        {
            int filled = 0;
            const char* p = text;
            while (*p != '\0' && filled < count)
            {
                while (*p == ' ' || *p == '\t' || *p == ',') ++p;
                if (*p == '\0') break;
                char* end = NULL;
                const long v = strtol(p, &end, 10);
                if (end == p) return false;
                out[filled++] = Clamp((int)v, 0, 5);
                p = end;
            }
            for (int i = filled; i < count; ++i) out[i] = -1;
            return filled > 0;
        }
    }

    void Defaults(Settings& out)
    {
        memset(&out, 0, sizeof(out));
        Copy(out.source, sizeof(out.source), "local");
        Copy(out.localFile, sizeof(out.localFile), "game:\\test.mp4");
        Copy(out.mode, sizeof(out.mode), "av");
        Copy(out.clock, sizeof(out.clock), "audio");
        out.pcmByteswap = false;
        out.threadCount = 2;
        for (int i = 0; i < kMaxDecodeThreads; ++i) out.decodeHw[i] = -1;
        // SMT pairs are 0/1, 2/3, 4/5 (XDK SetProcessor.cpp:111-116).
        // Render is on core 0 (HW0); decode workers on cores 1 and 2 so they
        // never compete with render for the same core's dispatch slots.
        out.decodeHw[0] = 2;   // core 1, thread 0
        out.decodeHw[1] = 4;   // core 2, thread 0
        out.decodeHw[2] = 5;   // third worker (optional) shares core 2
        out.hwRender = 0;      // core 0, thread 0
        out.hwNetwork = 1;     // core 0 sibling: light demux I/O
        // Audio feeder is timing-sensitive; put it on HW3 (core 1 sibling of
        // decode HW2) so it never shares a core with the heavy video decode
        // thread, which runs on HW5 alongside the XAudio2 mixer (both are
        // light/waiting most of the time).
        out.hwAudioFeeder = 3;
        // XAudio2 default is HW4, which is decode worker 1 in P1. Put the
        // mixer on HW5 instead (sibling of worker 2, which is only used when
        // 3 decode threads are configured).
        out.hwAudioMixer = 5;
        out.colourMatrix = kMatrixAuto;
        out.colourRange = kRangeAuto;
        out.frameQueueDepth = 4;
        out.networkRingMb = 12;
        out.avOffsetMs = 0;
        out.audioTargetMs = 500;
        out.audioBufferMs = 20;
        out.videoQueueMb = 12;
        out.audioRingMb = 2;
        out.seekStepS = 30;
        out.connectTimeoutMs = 10000;
    }

    bool Parse(const char* text, Settings& out, char* error, int errorSize)
    {
        Defaults(out);
        if (text == NULL) return false;
        const char* p = text;
        if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB &&
            (unsigned char)p[2] == 0xBF)
            p += 3;

        while (*p != '\0')
        {
            const char* end = p;
            while (*end != '\0' && *end != '\r' && *end != '\n') ++end;
            char line[512];
            const size_t length = (size_t)(end - p);
            if (length < sizeof(line))
            {
                memcpy(line, p, length);
                line[length] = '\0';
                char* start = line;
                while (*start == ' ' || *start == '\t') ++start;
                if (*start != '\0' && *start != ';' && *start != '#')
                {
                    char* equals = strchr(start, '=');
                    if (equals != NULL)
                    {
                        *equals = '\0';
                        char key[64];
                        Copy(key, sizeof(key), start);
                        size_t keyLen = strlen(key);
                        while (keyLen > 0 && (key[keyLen-1] == ' ' ||
                                              key[keyLen-1] == '\t'))
                            key[--keyLen] = '\0';
                        char* value = TrimValue(equals + 1);
                        if (EqualKey(key, "mode"))
                            Copy(out.mode, sizeof(out.mode), value);
                        else if (EqualKey(key, "clock"))
                            Copy(out.clock, sizeof(out.clock), value);
                        else if (EqualKey(key, "pcm_byteswap"))
                            out.pcmByteswap = (atoi(value) != 0);
                        else if (EqualKey(key, "source"))
                            Copy(out.source, sizeof(out.source), value);
                        else if (EqualKey(key, "local_file"))
                            Copy(out.localFile, sizeof(out.localFile), value);
                        else if (EqualKey(key, "thread_count") ||
                                 EqualKey(key, "decode_threads"))
                            out.threadCount = Clamp(atoi(value), 1, kMaxDecodeThreads);
                        else if (EqualKey(key, "decode_hw"))
                            ParseHwList(value, out.decodeHw, kMaxDecodeThreads);
                        else if (EqualKey(key, "decode_hw_thread_0"))
                            out.decodeHw[0] = Clamp(atoi(value), 0, 5);
                        else if (EqualKey(key, "decode_hw_thread_1"))
                            out.decodeHw[1] = Clamp(atoi(value), 0, 5);
                        else if (EqualKey(key, "decode_hw_thread_2"))
                            out.decodeHw[2] = Clamp(atoi(value), 0, 5);
                        else if (EqualKey(key, "hw_render"))
                            out.hwRender = Clamp(atoi(value), 0, 5);
                        else if (EqualKey(key, "hw_network"))
                            out.hwNetwork = Clamp(atoi(value), 0, 5);
                        else if (EqualKey(key, "hw_audio_feeder"))
                            out.hwAudioFeeder = Clamp(atoi(value), 0, 5);
                        else if (EqualKey(key, "hw_audio_mixer"))
                            out.hwAudioMixer = Clamp(atoi(value), 0, 5);
                        else if (EqualKey(key, "colour_matrix"))
                        {
                            if (EqualKey(value, "bt709")) out.colourMatrix = kMatrixBt709;
                            else if (EqualKey(value, "bt601")) out.colourMatrix = kMatrixBt601;
                            else out.colourMatrix = kMatrixAuto;
                        }
                        else if (EqualKey(key, "colour_range"))
                        {
                            if (EqualKey(value, "limited")) out.colourRange = kRangeLimited;
                            else if (EqualKey(value, "full")) out.colourRange = kRangeFull;
                            else out.colourRange = kRangeAuto;
                        }
                        else if (EqualKey(key, "frame_queue_depth"))
                            out.frameQueueDepth = Clamp(atoi(value), 3, 5);
                        else if (EqualKey(key, "network_ring_mb"))
                            out.networkRingMb = Clamp(atoi(value), 8, 16);
                        else if (EqualKey(key, "av_offset_ms"))
                            out.avOffsetMs = Clamp(atoi(value), -1000, 1000);
                        else if (EqualKey(key, "audio_target_ms"))
                            out.audioTargetMs = Clamp(atoi(value), 200, 2000);
                        else if (EqualKey(key, "audio_buffer_ms"))
                            out.audioBufferMs = Clamp(atoi(value), 10, 100);
                        else if (EqualKey(key, "video_queue_mb"))
                            out.videoQueueMb = Clamp(atoi(value), 8, 16);
                        else if (EqualKey(key, "audio_ring_mb"))
                            out.audioRingMb = Clamp(atoi(value), 2, 4);
                        else if (EqualKey(key, "seek_step_s"))
                            out.seekStepS = Clamp(atoi(value), 5, 600);
                        else if (EqualKey(key, "connect_timeout_ms"))
                            out.connectTimeoutMs = Clamp(atoi(value), 1000, 30000);
                    }
                }
            }
            p = end;
            while (*p == '\r' || *p == '\n') ++p;
        }
        if (error != NULL && errorSize > 0) error[0] = '\0';
        return true;
    }
}
