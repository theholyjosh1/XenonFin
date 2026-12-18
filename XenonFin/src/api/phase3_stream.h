// phase3_stream.h - Phase 3 spike: progressive MP4 stream URL builder.
//
// Parameter names were verified against Jellyfin 12.3's VideosController.cs
// (GET /Videos/{itemId}/stream.{container}) and against a live test server at
// 192.0.2.10:8096: the URL below returns HTTP 200 video/mp4 whose first
// bytes contain ftyp/isom with avc1 and mp4a (H.264 video, AAC audio).
//
// The caller appends "&api_key=<token>"; the token is never stored here.

#ifndef XENONFIN_API_PHASE3_STREAM_H
#define XENONFIN_API_PHASE3_STREAM_H

namespace phase3_stream
{
    // Builds the path+query for a forced H.264/AAC progressive MP4 transcode.
    // Returns false when the buffer is too small. host/itemId are not validated
    // beyond being copied; the spike hard-codes both.
    bool BuildProgressiveMp4Url(const char* itemId, char* out, int outSize);

    // Same shape but wmv2/wmav2 in ASF. Verified on the live server (HEAD ->
    // 200 video/x-ms-asf); XAV's documented WMV support makes this a fallback.
    bool BuildProgressiveWmvUrl(const char* itemId, char* out, int outSize);

    // Progressive MKV transcode - the container jellyfin360's proven player
    // uses. FFmpeg 0.6 in this tree has CONFIG_MATROSKA_DEMUXER 1.
    bool BuildProgressiveMkvUrl(const char* itemId, char* out, int outSize);

    // The single item used by the spike. Placeholder: put an item id from your
    // own server here (Jellyfin web UI, item page URL "id=...") before building.
    const char* const kItemId = "00000000000000000000000000000000";
}

#endif // XENONFIN_API_PHASE3_STREAM_H
