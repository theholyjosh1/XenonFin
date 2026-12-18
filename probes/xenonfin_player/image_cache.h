// image_cache.h - Jellyfin image fetch/decode/texture cache (A2).
// One JPEG fetch+decode per Update() frame, bounded in-memory LRU.
#pragma once
#include <xtl.h>
#include <string>

namespace xf
{
    class ImageCache
    {
    public:
        ImageCache();
        ~ImageCache();

        bool Startup(IDirect3DDevice9* device, const char* host, int port,
                     const char* token);
        void Shutdown();

        // key should be stable for this session; type:
        // Primary / Backdrop / Thumb / Chapter.
        void Request(const char* key, const char* itemId, const char* type,
                     int maxW, int maxH);

        // At most one pending request is processed per call.
        void Update(DWORD now);

        IDirect3DTexture9* Get(const char* key);
        void Clear();

        // Log cache totals once per second (never per frame).
        void TickStats(DWORD now);

    private:
        struct Entry
        {
            std::string key;
            IDirect3DTexture9* texture;
            DWORD bytes;
            DWORD lastUsed;
            enum { Queued, Loaded, Failed } state;
            std::string path;
        };
        IDirect3DDevice9* m_device;
        std::string m_host, m_token;
        int m_port;
        Entry m_entries[64];
        int m_count;
        DWORD m_bytes, m_budget;
        DWORD m_statsTick;
        int m_processed, m_failed;
    };
}
