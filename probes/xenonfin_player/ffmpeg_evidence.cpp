// One-shot FFmpeg registration evidence for the merged XenonFin app.
// Uses jellyfin360's FFmpeg headers; compiled only into XenonFinPlayer.
#include "Log.h"

#include "stdint.h"
#ifndef UINT64_C
#define UINT64_C(val) ((uint64_t)(val))
#endif
#ifndef INT64_C
#define INT64_C(val) ((int64_t)(val))
#endif

extern "C" {
#include "libavformat/avformat.h"
#include "libavcodec/avcodec.h"
}

void XfEvidence()
{
    Log::Write("FFMPEG evidence version=%u config=%s",
               avformat_version(), avformat_configuration());
    int formats = 0;
    AVInputFormat* f = NULL;
    while ((f = av_iformat_next(f)) != NULL)
    {
        if (formats < 12)
            Log::Write("FFMPEG iformat[%d]=%s", formats, f->name);
        ++formats;
    }
    Log::Write("FFMPEG iformats=%d matroska=%d mov=%d", formats,
               av_find_input_format("matroska") ? 1 : 0,
               av_find_input_format("mov") ? 1 : 0);
    int codecs = 0;
    AVCodec* c = NULL;
    while ((c = av_codec_next(c)) != NULL) ++codecs;
    Log::Write("FFMPEG codecs=%d", codecs);
}
