// summary.h - pure, explicitly typed once-per-second summary formatter.
#ifndef XENONFIN_PLAYER_SUMMARY_H
#define XENONFIN_PLAYER_SUMMARY_H

namespace player
{
    struct SummaryFields
    {
        long long driftMs;
        int       audioBufferedMs;
        int       underrun;
        long      droppedFrames;
        long      repeatedFrames;
        int       decodedFps;
        int       renderedFps;
        long      decodedAudio;
        int       queueVideo;
        int       queueAudio;
        double    decodeAvgMs;
        long      decodeMaxMs;
        double    renderAvgMs;
        long      freeMb;
        double    ratio;
        long      pcmDroppedBytes;
        long      videoDroppedPackets;
        unsigned long elapsedMs;
    };

    // Builds "[SUMMARY] ..." with every argument explicitly cast to the
    // width its format specifier expects (PPC varargs do not promote ints
    // to 64-bit automatically). Returns the number of bytes written.
    int FormatSummary(char* dst, int dstSize, const SummaryFields& f);
}

#endif // XENONFIN_PLAYER_SUMMARY_H
