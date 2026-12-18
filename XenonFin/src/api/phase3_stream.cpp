// phase3_stream.cpp - see phase3_stream.h for the verification evidence.

#include "phase3_stream.h"

#include <stdio.h>
#include <string.h>

namespace phase3_stream
{
    bool BuildProgressiveMp4Url(const char* itemId, char* out, int outSize)
    {
        if (itemId == 0 || out == 0 || outSize <= 0 || itemId[0] == '\0')
            return false;

        const int written = _snprintf(
            out, (size_t)outSize - 1,
            "/Videos/%s/stream.mp4"
            "?MediaSourceId=%s"
            "&VideoCodec=h264"
            "&AudioCodec=aac"
            "&AudioChannels=2"
            "&MaxWidth=640"
            "&MaxHeight=480"
            "&VideoBitrate=2000000"
            "&AudioBitrate=128000"
            "&Static=false"
            "&AllowVideoStreamCopy=false"
            "&AllowAudioStreamCopy=false"
            "&SubtitleStreamIndex=-1",
            itemId, itemId);
        if (written < 0 || written >= outSize - 1)
        {
            out[0] = '\0';
            return false;
        }
        out[outSize - 1] = '\0';
        return true;
    }

    bool BuildProgressiveWmvUrl(const char* itemId, char* out, int outSize)
    {
        if (itemId == 0 || out == 0 || outSize <= 0 || itemId[0] == '\0')
            return false;

        const int written = _snprintf(
            out, (size_t)outSize - 1,
            "/Videos/%s/stream.asf"
            "?MediaSourceId=%s"
            "&VideoCodec=wmv2"
            "&AudioCodec=wmav2"
            "&AudioChannels=2"
            "&MaxWidth=640"
            "&MaxHeight=480"
            "&VideoBitrate=1800000"
            "&AudioBitrate=128000"
            "&Static=false"
            "&AllowVideoStreamCopy=false"
            "&AllowAudioStreamCopy=false"
            "&SubtitleStreamIndex=-1",
            itemId, itemId);
        if (written < 0 || written >= outSize - 1)
        {
            out[0] = '\0';
            return false;
        }
        out[outSize - 1] = '\0';
        return true;
    }

    bool BuildProgressiveMkvUrl(const char* itemId, char* out, int outSize)
    {
        if (itemId == 0 || out == 0 || outSize <= 0 || itemId[0] == '\0')
            return false;
        const int written = _snprintf(
            out, (size_t)outSize - 1,
            "/Videos/%s/stream.mkv"
            "?MediaSourceId=%s"
            "&VideoCodec=h264"
            "&AudioCodec=aac"
            "&AudioChannels=2"
            "&MaxWidth=640"
            "&MaxHeight=480"
            "&VideoBitrate=2000000"
            "&AudioBitrate=128000"
            "&Static=false"
            "&AllowVideoStreamCopy=false"
            "&AllowAudioStreamCopy=false"
            "&SubtitleStreamIndex=-1",
            itemId, itemId);
        if (written < 0 || written >= outSize - 1)
        {
            out[0] = '\0';
            return false;
        }
        out[outSize - 1] = '\0';
        return true;
    }
}
