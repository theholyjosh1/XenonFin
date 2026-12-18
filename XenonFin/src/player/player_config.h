// player_config.h - portable player.ini configuration (no XDK headers).
#ifndef XENONFIN_PLAYER_CONFIG_H
#define XENONFIN_PLAYER_CONFIG_H

namespace player_config
{
    enum ColourMatrix { kMatrixAuto = 0, kMatrixBt709 = 1, kMatrixBt601 = 2 };
    enum ColourRange  { kRangeAuto = 0, kRangeLimited = 1, kRangeFull = 2 };

    const int kMaxDecodeThreads = 3;

    struct Settings
    {
        char source[32];
        char localFile[192];
        char mode[32];                          // tone | audio | video | av
        char clock[16];                         // audio | wall
        bool pcmByteswap;                       // default false (native BE)
        int  threadCount;                       // 1-3 for P1 comparison
        int  decodeHw[kMaxDecodeThreads];       // -1 = XDK default
        int  hwRender;                          // main thread
        int  hwNetwork;                         // HTTP/file producer
        int  hwAudioFeeder;                     // P2
        int  hwAudioMixer;                      // XAudio2 engine thread
        ColourMatrix colourMatrix;
        ColourRange  colourRange;
        int  frameQueueDepth;                   // 3-5
        int  networkRingMb;                     // 8-16
        int  avOffsetMs;                        // P2, +/-10 ms hotkey
        int  audioTargetMs;                     // minimum PCM queued ahead
        int  audioBufferMs;                     // per XAudio2 buffer
        int  videoQueueMb;                      // 8-16, byte-bounded
        int  audioRingMb;                       // 2-4, byte-bounded
        int  seekStepS;                         // P3
        int  connectTimeoutMs;
    };

    void Defaults(Settings& out);

    // Tolerant key=value parser: ';'/'#' comments, BOM, CRLF, quoted values,
    // mixed-case keys, spaces around '='. Unknown keys are ignored.
    // decodeHw may also be given as a comma list "decode_hw=1,2".
    bool Parse(const char* text, Settings& out, char* error, int errorSize);
}

#endif // XENONFIN_PLAYER_CONFIG_H
