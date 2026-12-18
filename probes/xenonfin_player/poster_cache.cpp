// poster_cache.cpp - see poster_cache.h.
#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include "poster_cache.h"
#include "gfx.h"
#include "Http.h"
#include "Log.h"
#define STBI_NO_PNG
#define STBI_NO_BMP
#define STBI_NO_PSD
#define STBI_NO_TGA
#define STBI_NO_GIF
#define STBI_NO_HDR
#define STBI_NO_PIC
#define STBI_NO_PNM
#include "stb_image.h"

namespace xf
{
    namespace
    {
        const int kMaxRunning = 3;
        const int kUploadsPerFrame = 2;
        const int kBudgetBytes = 40 * 1024 * 1024;
        const int kDiskCap = 1500;                 // files in game:\cache\img
        const DWORD kCpus[2] = { 1, 3 };           // as the engine's ImageCache.cpp:14

        unsigned Fnv(const std::string& s)
        {
            unsigned h = 2166136261u;
            for (size_t i = 0; i < s.size(); ++i) { h ^= (unsigned char)s[i]; h *= 16777619u; }
            return h;
        }

        bool ReadAll(const char* path, std::string& out)
        {
            HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, NULL);
            if (f == INVALID_HANDLE_VALUE) return false;
            const DWORD size = GetFileSize(f, NULL);
            out.resize(size);
            DWORD read = 0;
            const BOOL ok = size > 0 && ReadFile(f, &out[0], size, &read, NULL) && read == size;
            CloseHandle(f);
            return ok == TRUE;
        }

        void WriteAll(const char* path, const std::string& data)
        {
            HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, NULL);
            if (f == INVALID_HANDLE_VALUE) return;
            DWORD written = 0;
            WriteFile(f, data.data(), (DWORD)data.size(), &written, NULL);
            CloseHandle(f);
        }

        // Keeps the disk cache bounded: deletes the oldest files over the cap.
        void TrimDiskCache()
        {
            struct F { std::string name; FILETIME t; };
            std::vector<F> files;
            WIN32_FIND_DATAA fd;
            HANDLE h = FindFirstFileA("game:\\cache\\img\\*.jpg", &fd);
            if (h == INVALID_HANDLE_VALUE) return;
            do { F f; f.name = fd.cFileName; f.t = fd.ftLastWriteTime; files.push_back(f); }
            while (FindNextFileA(h, &fd));
            FindClose(h);
            int removed = 0;
            while ((int)files.size() > kDiskCap)
            {
                size_t oldest = 0;
                for (size_t i = 1; i < files.size(); ++i)
                    if (CompareFileTime(&files[i].t, &files[oldest].t) < 0) oldest = i;
                DeleteFileA(("game:\\cache\\img\\" + files[oldest].name).c_str());
                files.erase(files.begin() + oldest);
                ++removed;
            }
            Log::Write("IMG DISK CACHE %u files (cap %d), removed %d", (unsigned)files.size(),
                       kDiskCap, removed);
        }
    }

    PosterCache::PosterCache()
        : m_running(0), m_paused(false), m_started(false), m_bytes(0), m_statsTick(0),
          m_hitMem(0), m_hitDisk(0), m_net(0), m_fail(0), m_uploads(0), m_uploadMsMax(0) {}

    PosterCache::~PosterCache()
    {
        for (std::map<std::string, Entry>::iterator it = m_entries.begin(); it != m_entries.end(); ++it)
            gfx::Release(it->second.tex);
    }

    void PosterCache::Startup(const std::string& base, const std::string& headers)
    {
        m_base = base;
        m_headers = headers;
        CreateDirectoryA("game:\\cache", NULL);
        CreateDirectoryA("game:\\cache\\img", NULL);
        TrimDiskCache();
        if (!m_started) { m_tasks.Start(kCpus, 2); m_started = true; }
    }

    std::string PosterCache::Key(const std::string& path, int w, int h) const
    {
        char size[32];
        _snprintf(size, sizeof(size) - 1, "|%dx%d", w, h);
        size[sizeof(size) - 1] = '\0';
        return path + size;
    }

    PosterCache::Entry& PosterCache::Ensure(const std::string& path, int w, int h, int priority)
    {
        const std::string key = Key(path, w, h);
        std::map<std::string, Entry>::iterator it = m_entries.find(key);
        if (it != m_entries.end())
        {
            if (priority < it->second.priority) it->second.priority = priority;
            return it->second;
        }
        Entry e;
        e.tex = NULL;
        e.lastUsed = 0;
        e.priority = priority;
        e.w = w; e.h = h; e.bytes = 0;
        e.state = PS_QUEUED;
        // Jellyfin scales and crops to fill the box; JPEG (stb has no WebP).
        // h < 0: fit inside w x -h with the picture's own proportions (album
        // covers, channel logos); transparent logos get the card's dark colour
        // (ImageController backgroundColor, Optional. Apply a background color
        // for transparent images).
        char q[128];
        if (h < 0) _snprintf(q, sizeof(q) - 1, "maxWidth=%d&maxHeight=%d&quality=90&format=Jpg&backgroundColor=1E252C", w, -h);
        else _snprintf(q, sizeof(q) - 1, "fillWidth=%d&fillHeight=%d&quality=85&format=Jpg", w, h);
        q[sizeof(q) - 1] = '\0';
        e.url = m_base + path + (path.find('?') == std::string::npos ? "?" : "&") + q;
        return m_entries[key] = e;
    }

    IDirect3DTexture9* PosterCache::Get(const std::string& path, int w, int h, int priority)
    {
        if (path.empty() || m_base.empty()) return NULL;
        Entry& e = Ensure(path, w, h, priority);
        e.lastUsed = GetTickCount();
        if (e.state == PS_LOADED) { ++m_hitMem; return e.tex; }
        return NULL;
    }

    void PosterCache::Prefetch(const std::string& path, int w, int h, int priority)
    {
        if (!path.empty() && !m_base.empty()) Ensure(path, w, h, priority);
    }

    bool PosterCache::Failed(const std::string& path, int w, int h) const
    {
        std::map<std::string, Entry>::const_iterator it = m_entries.find(Key(path, w, h));
        return it != m_entries.end() && it->second.state == PS_FAILED;
    }

    void PosterCache::DropQueued()
    {
        for (std::map<std::string, Entry>::iterator it = m_entries.begin(); it != m_entries.end();)
            if (it->second.state == PS_QUEUED) it = m_entries.erase(it); else ++it;
    }

    void PosterCache::StartJobs()
    {
        while (!m_paused && m_running < kMaxRunning)
        {
            // Highest priority first (lowest number), then most recently wanted.
            std::map<std::string, Entry>::iterator best = m_entries.end();
            for (std::map<std::string, Entry>::iterator it = m_entries.begin(); it != m_entries.end(); ++it)
            {
                if (it->second.state != PS_QUEUED) continue;
                if (best == m_entries.end() || it->second.priority < best->second.priority ||
                    (it->second.priority == best->second.priority &&
                     it->second.lastUsed > best->second.lastUsed))
                    best = it;
            }
            if (best == m_entries.end()) return;
            best->second.state = PS_RUNNING;
            ++m_running;
            Job* job = new Job;
            job->key = best->first;
            job->url = best->second.url;
            char file[64];
            _snprintf(file, sizeof(file) - 1, "game:\\cache\\img\\%08x.jpg", Fnv(best->first));
            file[sizeof(file) - 1] = '\0';
            job->file = file;
            job->w = job->h = 0;
            job->pixels = NULL;
            job->fromDisk = job->ok = false;
            const std::string headers = m_headers;
            PosterCache* self = this;
            m_tasks.Post(
                [job, headers]()
                {
                    std::string body;
                    if (ReadAll(job->file.c_str(), body)) job->fromDisk = true;
                    else
                    {
                        Http::Response r = Http::Get(job->url, headers, 15000);
                        if (r.status != 200 || r.body.empty()) return;
                        body.swap(r.body);
                        WriteAll(job->file.c_str(), body);
                    }
                    int w = 0, h = 0, comp = 0;
                    unsigned char* rgb = stbi_load_from_memory((const unsigned char*)body.data(),
                                                               (int)body.size(), &w, &h, &comp, 3);
                    if (!rgb) { if (job->fromDisk) DeleteFileA(job->file.c_str()); return; }
                    if (w > 0 && h > 0 && w <= 1024 && h <= 1024)
                    {
                        // 0xAARRGGBB native DWORDs for D3DFMT_LIN_A8R8G8B8
                        // (GPUENDIAN_8IN32, d3d9types.h:1956).
                        job->pixels = new DWORD[w * h];
                        for (int i = 0; i < w * h; ++i)
                            job->pixels[i] = 0xFF000000 | ((DWORD)rgb[i * 3] << 16) |
                                             ((DWORD)rgb[i * 3 + 1] << 8) | rgb[i * 3 + 2];
                        job->w = w; job->h = h; job->ok = true;
                    }
                    stbi_image_free(rgb);
                },
                [job, self]()
                {
                    --self->m_running;
                    std::map<std::string, Entry>::iterator e = self->m_entries.find(job->key);
                    if (e != self->m_entries.end())
                    {
                        const DWORD t0 = GetTickCount();
                        e->second.tex = job->ok ? gfx::CreateArgb(job->w, job->h, job->pixels) : NULL;
                        const DWORD dt = GetTickCount() - t0;
                        if (dt > self->m_uploadMsMax) self->m_uploadMsMax = dt;
                        if (e->second.tex)
                        {
                            e->second.state = PS_LOADED;
                            e->second.bytes = job->w * job->h * 4;
                            self->m_bytes += e->second.bytes;
                            ++self->m_uploads;
                            if (job->fromDisk) ++self->m_hitDisk; else ++self->m_net;
                        }
                        else { e->second.state = PS_FAILED; ++self->m_fail; }
                    }
                    delete[] job->pixels;
                    delete job;
                });
        }
    }

    void PosterCache::Evict(DWORD now)
    {
        while (m_bytes > kBudgetBytes)
        {
            std::map<std::string, Entry>::iterator oldest = m_entries.end();
            for (std::map<std::string, Entry>::iterator it = m_entries.begin(); it != m_entries.end(); ++it)
                if (it->second.state == PS_LOADED && now - it->second.lastUsed > 500 &&
                    (oldest == m_entries.end() || it->second.lastUsed < oldest->second.lastUsed))
                    oldest = it;
            if (oldest == m_entries.end()) return;
            m_bytes -= oldest->second.bytes;
            gfx::Release(oldest->second.tex);
            m_entries.erase(oldest);
        }
    }

    void PosterCache::Pump(DWORD now)
    {
        m_tasks.Pump(kUploadsPerFrame);
        StartJobs();
        Evict(now);
        if (now - m_statsTick >= 1000)
        {
            m_statsTick = now;
            int queued = 0, loaded = 0;
            for (std::map<std::string, Entry>::iterator it = m_entries.begin(); it != m_entries.end(); ++it)
            {
                if (it->second.state == PS_QUEUED) ++queued;
                else if (it->second.state == PS_LOADED) ++loaded;
            }
            if (queued || m_running || m_uploads || m_fail)
                Log::Write("IMG STATS loaded=%d queued=%d running=%d ram=%d/%d KB uploads=%d (disk %d, net %d) fail=%d upload_ms_max=%lu",
                           loaded, queued, m_running, m_bytes / 1024, kBudgetBytes / 1024,
                           m_uploads, m_hitDisk, m_net, m_fail, (unsigned long)m_uploadMsMax);
            m_uploads = m_hitDisk = m_net = m_fail = 0;
            m_uploadMsMax = 0;
            m_hitMem = 0;
        }
    }
}
