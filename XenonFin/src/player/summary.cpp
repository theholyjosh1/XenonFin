// summary.cpp - see summary.h. Pure C++03, desktop-tested.
#include "summary.h"

#include <stdio.h>
#include <string.h>

namespace player
{
    int FormatSummary(char* dst, int dstSize, const SummaryFields& f)
    {
        if (dst == NULL || dstSize <= 0) return -1;
        // Every specifier is matched to an explicit cast. On the PPC varargs
        // convention a long long must be passed as long long, and an
        // unsigned long elapsed value must not be read as a pointer.
        const int n = _snprintf(dst, (size_t)dstSize - 1,
            "[SUMMARY] drift=%+lldms audio_buffered=%dms underrun=%d "
            "drop=%ld repeat=%ld video=%d/%d audio=%ld "
            "queue_v=%d queue_a=%d decode_avg=%.2fms decode_max=%ldms "
            "render_avg=%.2fms free=%ldMB ratio=%.2f "
            "pcm_drop=%ld vid_pkt_drop=%ld elapsed=%lums",
            (long long)f.driftMs,
            (int)f.audioBufferedMs,
            (int)f.underrun,
            (long)f.droppedFrames,
            (long)f.repeatedFrames,
            (int)f.decodedFps,
            (int)f.renderedFps,
            (long)f.decodedAudio,
            (int)f.queueVideo,
            (int)f.queueAudio,
            (double)f.decodeAvgMs,
            (long)f.decodeMaxMs,
            (double)f.renderAvgMs,
            (long)f.freeMb,
            (double)f.ratio,
            (long)f.pcmDroppedBytes,
            (long)f.videoDroppedPackets,
            (unsigned long)f.elapsedMs);
        dst[dstSize - 1] = '\0';
        return n;
    }
}
