// poster_cache.h - Jellyfin artwork for the NXE UI (U4).
// Worker threads: HTTP GET (or the disk cache game:\cache\img) + JPEG decode
// (stb_image). Render thread: texture upload, at most kUploadsPerFrame per
// frame. Bounded RAM LRU; requests carry a priority (0 = on screen now).
#pragma once
#include <xtl.h>
#include <string>
#include <map>
#include <vector>
#include "Tasks.h"

namespace xf
{
    // Outside the class: VS2010 lambdas cannot name nested types.
    enum PosterState { PS_QUEUED, PS_RUNNING, PS_LOADED, PS_FAILED };

    class PosterCache
    {
    public:
        PosterCache();
        ~PosterCache();

        void Startup(const std::string& base, const std::string& headers);
        // After signing in again (new token). Render thread; jobs copy it.
        void SetHeaders(const std::string& headers) { m_headers = headers; }

        // path = Jellyfin image path (/Items/<id>/Images/Primary?tag=..).
        // Returns the texture if loaded, else NULL and queues it.
        IDirect3DTexture9* Get(const std::string& path, int w, int h, int priority = 0);
        // Queue without touching recency (prefetch).
        void Prefetch(const std::string& path, int w, int h, int priority);
        bool Failed(const std::string& path, int w, int h) const;

        // Render thread, once per frame.
        void Pump(DWORD now);
        void SetPaused(bool paused) { m_paused = paused; }   // during playback
        void DropQueued();                                    // forget prefetches

    private:
        struct Entry
        {
            IDirect3DTexture9* tex;
            DWORD lastUsed;
            int priority;
            int w, h, bytes;
            PosterState state;
            std::string url;
        };
        struct Job
        {
            std::string key, url, file;
            int w, h;
            DWORD* pixels;
            bool fromDisk, ok;
        };
        void StartJobs();
        void Evict(DWORD now);
        std::string Key(const std::string& path, int w, int h) const;
        Entry& Ensure(const std::string& path, int w, int h, int priority);

        TaskQueue m_tasks;
        std::string m_base, m_headers;
        std::map<std::string, Entry> m_entries;
        int m_running;
        bool m_paused, m_started;
        int m_bytes;
        DWORD m_statsTick;
        int m_hitMem, m_hitDisk, m_net, m_fail, m_uploads;
        DWORD m_uploadMsMax;
    };
}
