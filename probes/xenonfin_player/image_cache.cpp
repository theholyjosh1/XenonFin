// image_cache.cpp - time-sliced Jellyfin JPEG pipeline, stb_image decoder.
#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include "image_cache.h"
#include "api/http_message.h"
#include "platform/xbox/net_http.h"
#include "Log.h"
#define STBI_NO_PNG
#define STBI_NO_BMP
#define STBI_NO_PSD
#define STBI_NO_TGA
#define STBI_NO_GIF
#define STBI_NO_HDR
#define STBI_NO_PIC
#define STBI_NO_DDS
#define STBI_NO_PNM
#define STBI_NO_GIF
#include "stb_image.h"

namespace xf
{
    namespace
    {
        void FillTexture(IDirect3DTexture9* tex, const unsigned char* rgb,
                         int w, int h)
        {
            D3DLOCKED_RECT lr;
            tex->BlockUntilNotBusy();   // FFPlayer.cpp:1148
            tex->LockRect(0, &lr, NULL, 0);
            unsigned char* dst = (unsigned char*)lr.pBits;
            for (int y = 0; y < h; ++y)
            {
                DWORD* words = (DWORD*)dst;
                for (int x = 0; x < w; ++x)
                {
                    const unsigned char* s = rgb + (y * w + x) * 3;
                    // D3DFMT_A8R8G8B8 is GPUENDIAN_8IN32 and equals
                    // D3DCOLOR (d3d9types.h:41,1956): write the native
                    // big-endian DWORD 0xAARRGGBB.
                    words[x] = 0xFF000000 | ((DWORD)s[0] << 16) |
                               ((DWORD)s[1] << 8) | (DWORD)s[2];
                }
                dst += lr.Pitch;
            }
            tex->UnlockRect(0);
        }
    }

    ImageCache::ImageCache()
        : m_device(NULL), m_port(80), m_count(0), m_bytes(0),
          m_budget(24 * 1024 * 1024), m_statsTick(0),
          m_processed(0), m_failed(0) {}

    ImageCache::~ImageCache() { Shutdown(); }

    bool ImageCache::Startup(IDirect3DDevice9* device, const char* host,
                             int port, const char* token)
    {
        m_device = device;
        m_host = host ? host : "";
        m_port = port;
        m_token = token ? token : "";
        Log::Write("IMAGE CACHE ready host=%s:%d budget=%u MB",
                   m_host.c_str(), m_port, m_budget / (1024 * 1024));
        return m_device != NULL;
    }

    void ImageCache::Shutdown()
    {
        Clear();
        m_device = NULL;
    }

    void ImageCache::Request(const char* key, const char* itemId,
                             const char* type, int maxW, int maxH)
    {
        if (!key || !itemId || !type || m_count >= (int)(sizeof(m_entries)/sizeof(m_entries[0])))
            return;
        for (int i = 0; i < m_count; ++i)
            if (m_entries[i].key == key) { m_entries[i].lastUsed = GetTickCount(); return; }
        ImageCache::Entry& e = m_entries[m_count++];
        e.key = key;
        e.texture = NULL;
        e.bytes = 0;
        e.lastUsed = GetTickCount();
        e.state = Entry::Queued;
        char path[320];
        _snprintf(path, sizeof(path) - 1,
                  "/Items/%s/Images/%s?maxWidth=%d&maxHeight=%d&quality=75&format=Jpg",
                  itemId, type, maxW, maxH);
        path[sizeof(path) - 1] = '\0';
        e.path = path;
    }

    void ImageCache::Update(DWORD now)
    {
        if (!m_device) return;
        int pending = -1;
        for (int i = 0; i < m_count; ++i)
            if (m_entries[i].state == Entry::Queued) { pending = i; break; }
        if (pending < 0) return;

        ImageCache::Entry& e = m_entries[pending];
        http::Request req;
        http::Response resp;
        char err[128] = "";
        memset(&req, 0, sizeof(req));
        memset(&resp, 0, sizeof(resp));
        strcpy_s(req.method, sizeof(req.method), "GET");
        strcpy_s(req.host, sizeof(req.host), m_host.c_str());
        req.port = m_port;
        strcpy_s(req.path, sizeof(req.path), e.path.c_str());
        http::SetHeader(req, "X-Emby-Token", m_token.c_str());
        http::SetHeader(req, "Accept", "image/jpeg");
        if (!net_http::Perform(req, resp, err, sizeof(err), 8000) ||
            (resp.status != 200 && resp.status != 206) || resp.bodyLength <= 0)
        {
            Log::Write("IMAGE fail key=%s status=%d %s", e.key.c_str(),
                       resp.status, err);
            e.state = Entry::Failed;
            ++m_failed;
            return;
        }
        int w = 0, h = 0, comp = 0;
        unsigned char* pixels = stbi_load_from_memory(
            (const unsigned char*)resp.body, resp.bodyLength, &w, &h, &comp, 3);
        if (!pixels || w <= 0 || h <= 0 || w > 1024 || h > 1024)
        {
            Log::Write("IMAGE decode fail key=%s bytes=%d", e.key.c_str(),
                       resp.bodyLength);
            if (pixels) stbi_image_free(pixels);
            e.state = Entry::Failed;
            ++m_failed;
            return;
        }
        IDirect3DTexture9* tex = NULL;
        if (SUCCEEDED(m_device->CreateTexture(w, h, 1, 0, D3DFMT_LIN_A8R8G8B8,
                                              0 /*D3DPOOL_DEFAULT*/, &tex, NULL)))
        {
            FillTexture(tex, pixels, w, h);
            m_bytes += (DWORD)(w * h * 4);
        }
        stbi_image_free(pixels);
        e.texture = tex;
        e.bytes = (DWORD)(w * h * 4);
        e.state = tex ? Entry::Loaded : Entry::Failed;
        ++m_processed;
        Log::Write("IMAGE loaded key=%s %dx%d %u KB", e.key.c_str(), w, h,
                   e.bytes / 1024);

        // Evict least-recently-used textures until the budget is respected.
        while (m_bytes > m_budget)
        {
            int oldest = -1;
            for (int i = 0; i < m_count; ++i)
                if (m_entries[i].state == Entry::Loaded &&
                    (oldest < 0 || m_entries[i].lastUsed < m_entries[oldest].lastUsed))
                    oldest = i;
            if (oldest < 0) break;
            if (m_entries[oldest].texture) m_entries[oldest].texture->Release();
            m_bytes -= m_entries[oldest].bytes;
            Log::Write("IMAGE evict %s", m_entries[oldest].key.c_str());
            for (int j = oldest; j + 1 < m_count; ++j) m_entries[j] = m_entries[j+1];
            --m_count;
        }
    }

    IDirect3DTexture9* ImageCache::Get(const char* key)
    {
        if (!key) return NULL;
        for (int i = 0; i < m_count; ++i)
            if (m_entries[i].key == key && m_entries[i].state == Entry::Loaded)
            {
                m_entries[i].lastUsed = GetTickCount();
                return m_entries[i].texture;
            }
        return NULL;
    }

    void ImageCache::Clear()
    {
        for (int i = 0; i < m_count; ++i)
            if (m_entries[i].texture) m_entries[i].texture->Release();
        m_count = 0;
        m_bytes = 0;
    }

    void ImageCache::TickStats(DWORD now)
    {
        if (now - m_statsTick < 1000) return;
        m_statsTick = now;
        int loaded = 0, queued = 0, failed = 0;
        for (int i = 0; i < m_count; ++i)
        {
            if (m_entries[i].state == Entry::Loaded) ++loaded;
            else if (m_entries[i].state == Entry::Queued) ++queued;
            else ++failed;
        }
        // No documented XDK memory-query API is available in this SDK's
        // headers, so report our own bounded texture budget instead.
        Log::Write("IMAGE STATS loaded=%d queued=%d failed=%d bytes=%u/%u processed=%d failedRequests=%d",
                   loaded, queued, failed, m_bytes, m_budget, m_processed, m_failed);
    }
}
