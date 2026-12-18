// nxe_ui.cpp - see nxe_ui.h. Layout numbers come from docs/UI_SPEC.md; the
// look follows the Xbox 360 NXE dashboard style with own drawing code.
#include <xtl.h>
#include <winsockx.h>
#include <math.h>
#include <stdio.h>
#include <functional>
#include "nxe_ui.h"
#include "gfx.h"
#include "Http.h"
#include "Json.h"
#include "Log.h"
#include "ui/safe_rect.h"
#include "ui/calibration_state.h"

namespace nxe
{
    namespace
    {
        // ---- palette (sampled from the NXE references) ----
        const DWORD kSkyTop = 0xFF0D1317, kSkyHorizon = 0xFF16191C;
        const DWORD kFloorTop = 0xFF555A61, kFloorMid = 0xFFA0A6AA, kFloorBottom = 0xFF6A737B;
        const DWORD kWhite = 0xFFFFFFFF;
        const DWORD kHeaderDim = 0xFF8A9095;      // "Top Movies"
        const DWORD kFloorText = 0xFF1E2226;      // dark text on the light floor
        const DWORD kFloorText2 = 0xFF454D54;
        const DWORD kPanelTop = 0xF03E5560, kPanelBottom = 0xF41C2E3C;
        const DWORD kPanelText2 = 0xFFAEB9C3, kPanelText3 = 0xFF7C8791;
        const DWORD kGlossTop = 0xFF9BD044, kGlossBottom = 0xFF4E9A12;
        const DWORD kTrack = 0xFF2E2E2E, kFillTop = 0xFF9BD044, kFillBottom = 0xFF4E9A12;
        const DWORD kShadow = 0x90000000;

        // ---- home carousel slots (UI_SPEC.md: x %W, heights %H) ----
        // index 0 = leaving to the left, 1 = focused slot, 2.. = queue.
        const int kSlots = 9;
        const float kSlotX[kSlots] = { -170, 25, 192, 339, 466, 574, 668, 750, 820 };
        const float kSlotW[kSlots] = { 164, 164, 144, 124, 106, 91, 78, 66, 56 };
        const float kSlotBright[kSlots] = { 1.0f, 1.0f, 0.9f, 0.84f, 0.78f, 0.72f, 0.66f, 0.6f, 0.6f };
        const float kSlotAlpha[kSlots] = { 0, 1, 1, 1, 1, 1, 1, 1, 0 };
        const float kPosterAspect = 1.5f;        // 2:3 posters
        const float kCarouselY = 258;            // poster centre line
        const float kHorizon = 278;              // 58% H, sharp horizon
        const int kPosterW = 172, kPosterH = 258; // requested poster size
        const int kStillW = 320, kStillH = 180;
        const int kBackW = 640, kBackH = 360;
        const int kPage = 30;

        // ---- header stack: level 0 = focused (bottom), 1.. above ----
        const float kStackY[5] = { 120, 86, 58, 36, 20 };
        const float kStackSize[5] = { 32, 32, 24, 19, 16 };   // [0] = leaving below
        const DWORD kStackColor[5] = { 0x00FFFFFF, 0xFFFFFFFF, 0xFF8A9095, 0xFF50565B, 0x0050565B };

        const char* kFields = "Fields=Overview,ChildCount,RecursiveItemCount,ParentId,SeriesPrimaryImage"
                              "&EnableImageTypes=Primary,Backdrop,Thumb&ImageTypeLimit=1";

        float Clamp01(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }
        float EaseOut(float t) { t = Clamp01(t); const float u = 1 - t; return 1 - u * u * u; }
        float Lerp(float a, float b, float t) { return a + (b - a) * t; }
        DWORD Mix(DWORD a, DWORD b, float t)
        {
            t = Clamp01(t);
            DWORD out = 0;
            for (int s = 0; s < 32; s += 8)
            {
                const float ca = (float)((a >> s) & 255), cb = (float)((b >> s) & 255);
                out |= ((DWORD)(ca + (cb - ca) * t + 0.5f) & 255) << s;
            }
            return out;
        }
        DWORD Alpha(DWORD c, float a)
        {
            const DWORD na = (DWORD)((c >> 24) * Clamp01(a) + 0.5f);
            return (c & 0x00FFFFFF) | (na << 24);
        }
        DWORD Gray(float bright, float alpha)
        {
            const DWORD v = (DWORD)(Clamp01(bright) * 255 + 0.5f);
            return ((DWORD)(Clamp01(alpha) * 255 + 0.5f) << 24) | (v << 16) | (v << 8) | v;
        }
        float Tween(float from, float to, DWORD start, DWORD now, DWORD ms)
        { return Lerp(from, to, EaseOut((float)(now - start) / ms)); }
        // Second line of an Options tile (and the info line under it).
        std::wstring OptionTileSub(const std::string& id)
        {
            if (id == "video") return L"Picture and quality";
            if (id == "audio") return L"Subtitles and sound";
            if (id == "library") return L"Live TV and music";
            if (id == "albums") return L"Browse by album";
            if (id == "artists") return L"Browse by artist";
            if (id == "shuffle") return L"Play all at random";
            if (id == "about") return L"XenonFin and server";
            return L"Leave this account";
        }
        std::wstring OptionInfo(const std::string& id)
        {
            if (id == "video") return L"Streaming quality, widescreen video and screen edges";
            if (id == "audio") return L"Subtitles and sound output";
            if (id == "library") return L"Show Live TV and Music on the home screen";
            if (id == "albums") return L"Every album in your music libraries";
            if (id == "artists") return L"Album artists A to Z";
            if (id == "shuffle") return L"100 random songs from your music libraries";
            if (id == "about") return L"Version, server and credits";
            return L"Sign out of Jellyfin on this console";
        }
        // Left-pointing triangle (mirror of Triangle).
        void TriangleLeft(float x, float y, float size, DWORD c)
        {
            const int n = 10;
            for (int i = 0; i < n; ++i)
            {
                const float t = (i + 0.5f) / n;
                const float w = size * 0.87f * (1 - fabsf(t - 0.5f) * 2);
                gfx::Rect(x + size * 0.87f - w, y + i * size / n, w, size / n + 0.3f, c);
            }
        }
        // NXE box art corners: ~4 px on the focused 164 px poster, scaling down.
        float PosterRadius(float w) { const float r = w * 0.026f; return r < 1.5f ? 1.5f : r; }

        std::wstring Num(int v) { wchar_t b[16]; swprintf_s(b, L"%d", v); return b; }
        std::wstring Clock(double s)
        {
            if (s < 0) s = 0;
            const int t = (int)s, h = t / 3600, m = (t / 60) % 60, sec = t % 60;
            wchar_t b[32];
            if (h) swprintf_s(b, L"%d:%02d:%02d", h, m, sec); else swprintf_s(b, L"%d:%02d", m, sec);
            return b;
        }
        std::wstring Wide(const std::string& s) { return xf::Fonts::FromUtf8(s.c_str()); }
        // For the log: %S stops at characters the narrow CRT cannot convert (e.g. U+2022).
        std::string Ascii(const std::wstring& w)
        {
            std::string s;
            for (size_t i = 0; i < w.size(); ++i) s += w[i] < 128 ? (char)w[i] : (w[i] == 0x2022 ? '|' : '?');
            return s;
        }
        bool IsEpisode(const Jellyfin::Item& it) { return it.type == "episode"; }

        // Loads a private ARGB image baked by tools/uibake (XBI1, w, h, A R G B bytes).
        IDirect3DTexture9* LoadXbi(const char* path)
        {
            HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, NULL);
            if (f == INVALID_HANDLE_VALUE) return NULL;
            const DWORD size = GetFileSize(f, NULL);
            std::vector<unsigned char> d(size > 8 ? size : 8);
            DWORD read = 0;
            ReadFile(f, &d[0], size, &read, NULL);
            CloseHandle(f);
            if (read != size || size < 8 || memcmp(&d[0], "XBI1", 4) != 0) return NULL;
            const int w = d[4] | (d[5] << 8), h = d[6] | (d[7] << 8);
            if (w <= 0 || h <= 0 || 8 + (DWORD)(w * h * 4) > size) return NULL;
            std::vector<DWORD> px(w * h);
            const unsigned char* p = &d[8];
            for (int i = 0; i < w * h; ++i, p += 4)
                px[i] = ((DWORD)p[0] << 24) | ((DWORD)p[1] << 16) | ((DWORD)p[2] << 8) | p[3];
            return gfx::CreateArgb(w, h, &px[0]);
        }

        // Play triangle from horizontal slices (gfx has no rotation).
        void Triangle(float x, float y, float size, DWORD c)
        {
            const int n = 10;
            for (int i = 0; i < n; ++i)
            {
                const float t = (i + 0.5f) / n;
                const float w = size * 0.87f * (1 - fabsf(t - 0.5f) * 2);
                gfx::Rect(x, y + i * size / n, w, size / n + 0.3f, c);
            }
        }

        // Result holders moved between the worker and the render thread.
        struct HomeData { Jellyfin::Result sections, resume, nextUp, latest; int channels; };

        // Live TV channel list (LiveTvController GET /LiveTv/Channels; no
        // programme data: addCurrentProgram=false, the guide is not shown).
        const char* kChannels = "/LiveTv/Channels?addCurrentProgram=false&EnableImages=true&ImageTypeLimit=1"
                                "&EnableImageTypes=Primary&EnableUserData=false";
        const char* kMusicFields = "Fields=ChildCount,ParentId&EnableImageTypes=Primary&ImageTypeLimit=1";
        struct DetailsData
        {
            Jellyfin::Result item;
            std::vector<Track> audio, subs;
            std::wstring video;
            bool streamsOk;
        };
    }

    Shell::Shell()
        : m_api(NULL), m_host(NULL), m_sphere(NULL), m_screen(HOME), m_row(0), m_prevRow(0),
          m_stackFrom(0), m_stackTo(0), m_stackStart(0), m_rowChange(0), m_homeLoading(false),
          m_homeLoaded(false), m_detailsFromList(false), m_gen(0), m_focusSince(0), m_repDir(0),
          m_repStart(0), m_repLast(0), m_marqueeRepeats(3), m_barPoke(0), m_barAlpha(0),
          m_barTick(0), m_frameTick(0), m_frameMax(0), m_frameSum(0), m_frames(0), m_playing(false),
          m_fx(0), m_fy(0), m_fs(1), m_sx(0), m_sy(0), m_ss(1), m_optPage("video"), m_optFocus(0),
          m_confirm(false), m_confirmFocus(0), m_signingOut(false), m_liveTvAvailable(false),
          m_musicAvailable(false), m_queuePos(0), m_music(false), m_live(false), m_musFocus(0), m_trackSince(0),
          m_calib(NULL),
          m_transPending(false), m_transStart(0), m_transIn(0), m_notify(NULL), m_wsCheckTick(0), m_kb(0), m_kbRetryUntil(0), m_kbPending(0), m_loginStep(0), m_loginFocus(0),
          m_loginQc(false), m_loginBusy(false), m_loginAction(0), m_loginSearching(false), m_qcPollTick(0),
          m_qcPolling(false), m_loginGen(0),
          m_ctrlOpen(false), m_ctrlFocus(0), m_ctrlPoke(0), m_playInfo(false), m_barDismissed(false), m_volume(100),
          m_muted(false), m_volDir(0), m_volStart(0), m_volLast(0), m_volRep(0), m_volLogTick(0), m_volLogged(100),
          m_osdKind(0), m_osdTick(0), m_pAudioSel(0), m_pSubSel(-1), m_pGen(0)
    {
        memset(&m_settings, 0, sizeof(m_settings));
        m_settings.quality = 2;
        m_settings.subtitles = 1;
        for (int i = 0; i < 4; ++i) m_buttons[i] = NULL;
        m_details.loading = m_details.loaded = false;
        m_details.scroll = m_details.button = 0;
        m_details.gen = 0;
    }

    Shell::~Shell()
    {
        for (int i = 0; i < 4; ++i) gfx::Release(m_buttons[i]);
        gfx::Release(m_sphere);
        delete (ui::CalibrationState*)m_calib;
    }

    bool Shell::Startup(const char* fontPath, const char* fallbackFont)
    {
        if (!m_fonts.Load(fontPath) && fallbackFont) m_fonts.Load(fallbackFont);
        static const char* const names[4] = { "game:\\btn_a.xbi", "game:\\btn_b.xbi",
                                              "game:\\btn_x.xbi", "game:\\btn_y.xbi" };
        int found = 0;
        for (int i = 0; i < 4; ++i) if ((m_buttons[i] = LoadXbi(names[i])) != NULL) ++found;
        m_sphere = LoadXbi("game:\\sphere.xbi");
        m_symbols.Load("game:\\convsym.xfp");   // XDK Convection Symbol (LB/RB/Back/Start/Xbox)
        Log::Write("NXE SHELL font=%s buttons=%d/4 (%s) sphere=%s symbols=%d", m_fonts.Ready() ? m_fonts.Name() : "none",
                   found, found == 4 ? "SDK images" : "procedural", m_sphere ? "image" : "procedural",
                   m_symbols.Ready() ? 1 : 0);
        static const DWORD cpu[1] = { 1 };   // as the engine's API queue (main.cpp:255)
        m_tasks.Start(cpu, 1);
        // U8: documented system notifications (xam.h:636 XNOTIFY_SYSTEM,
        // :738 XNotifyCreateListener, :745 XNotifyGetNext), logged in Pump.
        m_notify = XNotifyCreateListener(XNOTIFY_SYSTEM);
        Log::Write("NOTIFY listener %s", m_notify ? "ok" : "failed");
        return m_fonts.Ready();
    }

    void Shell::Connect(Jellyfin::Client* api, Host* host)
    {
        const bool again = m_api != NULL;
        m_api = api;
        m_host = host;
        if (!api) return;
        if (again) m_images.SetHeaders(api->Headers());   // signed in again: new token
        else m_images.Startup(api->Base(), api->Headers());
        StartRemoteMessages();
        m_homeLoaded = false;
        m_screen = HOME;
        LoadHome();
    }

    // ------------------------------------------------------------ safe area

    void Shell::SetScreen(float ox, float oy, float scale)
    {
        m_fx = ox; m_fy = oy; m_fs = scale;
        UpdateSafe();
    }

    void Shell::SetSettings(const Settings& s)
    {
        m_settings = s;
        m_playInfo = s.stats != 0;
        UpdateSafe();
    }

    void Shell::UpdateSafe()
    {
        // The insets are the parts of the 640x480 picture the TV hides
        // (overscan), set on the screen-edges screen. The whole design is
        // scaled uniformly into the rest and centred; ClampInsets keeps at
        // least 400x300 (XenonFin/src/ui/safe_rect.cpp, Phase 1.2).
        ui::SafeInsets in;
        in.left = m_settings.safe[0]; in.top = m_settings.safe[1];
        in.right = m_settings.safe[2]; in.bottom = m_settings.safe[3];
        in = ui::ClampInsets(in, 640, 480);
        const float w = 640.0f - in.left - in.right, h = 480.0f - in.top - in.bottom;
        const float s = w / 640.0f < h / 480.0f ? w / 640.0f : h / 480.0f;
        const float cx = in.left + (w - 640.0f * s) * 0.5f, cy = in.top + (h - 480.0f * s) * 0.5f;
        m_sx = m_fx + cx * m_fs;
        m_sy = m_fy + cy * m_fs;
        m_ss = s * m_fs;
        Log::Write("SAFE AREA L%d T%d R%d B%d -> scale %.3f at %.1f,%.1f", in.left, in.top, in.right,
                   in.bottom, s, cx, cy);
    }

    void Shell::UseFull() { gfx::SetTransform(m_fx, m_fy, m_fs); }
    void Shell::UseSafe() { gfx::SetTransform(m_sx, m_sy, m_ss); }
    float Shell::FullY(float safeY) const { return (m_sy + safeY * m_ss - m_fy) / m_fs; }

    // ------------------------------------------------------------------ data

    std::string Shell::PosterPath(const Jellyfin::Item& it)
    {
        // Continue Watching / Next Up episodes use the SERIES poster (U2).
        if (IsEpisode(it) && !it.grandparentThumb.empty()) return it.grandparentThumb;
        if (it.type == "season" && it.thumb.empty()) return it.grandparentThumb;
        return it.thumb;
    }

    void Shell::LoadHome()
    {
        if (!m_api || m_homeLoading) return;
        m_homeLoading = true;
        m_homeError.clear();
        HomeData* d = new HomeData;
        Jellyfin::Client* api = m_api;
        const DWORD t0 = GetTickCount();
        const std::string f = kFields;
        m_tasks.Post(
            [d, api, f]()
            {
                d->sections = api->Sections();
                d->resume = api->Browse("/UserItems/Resume?MediaTypes=Video&" + f, 0, 40);
                d->nextUp = api->Browse("/Shows/NextUp?EnableRewatching=false&" + f, 0, 40);
                d->latest = api->Browse("/Items/Latest?Limit=40&IncludeItemTypes=Movie,Series,Episode&" + f);
                // Library Options: Live TV can be turned on only when the server has channels.
                d->channels = 0;
                for (size_t i = 0; i < d->sections.items.size(); ++i)
                    if (d->sections.items[i].collectionType == "livetv")
                    {
                        const Jellyfin::Result ch = api->Browse(kChannels, 0, 1);
                        d->channels = ch.ok ? ch.total : 0;
                        break;
                    }
            },
            [this, d, t0]()
            {
                m_homeLoading = false;
                if (!d->sections.ok)
                {
                    m_homeError = d->sections.error.empty() ? "Can't reach the server" : d->sections.error;
                    Log::Write("HOME load failed: %s", m_homeError.c_str());
                    delete d;
                    return;
                }
                std::vector<Row> cats3;
                struct Cat { Jellyfin::Result* r; RowKind k; const wchar_t* name; };
                Cat cats[3] = { { &d->resume, ROW_RESUME, L"Continue Watching" },
                                { &d->nextUp, ROW_NEXTUP, L"Next Up" },
                                { &d->latest, ROW_LATEST, L"Recently Added" } };
                for (int c = 0; c < 3; ++c)
                {
                    // Home categories without items are left out (U2, DECISIONS).
                    if (!cats[c].r->ok || cats[c].r->items.empty()) continue;
                    Row row;
                    row.kind = cats[c].k;
                    row.name = cats[c].name;
                    row.items.swap(cats[c].r->items);
                    row.total = (int)row.items.size();
                    row.loaded = true;
                    InitRow(row);
                    cats3.push_back(row);
                }
                m_sections = d->sections.items;
                m_liveTvAvailable = d->channels > 0;
                m_musicAvailable = false;
                for (size_t i = 0; i < m_sections.size(); ++i)
                {
                    const Jellyfin::Item& lib = m_sections[i];
                    if (lib.collectionType == "music") m_musicAvailable = true;
                    Log::Write("LIBRARY '%S' type=%s", lib.title.c_str(), lib.collectionType.c_str());
                }
                Log::Write("LIBRARY OPTIONS live_tv=%d (channels=%d available=%d) music=%d (available=%d)",
                           m_settings.liveTv, d->channels, m_liveTvAvailable ? 1 : 0, m_settings.music,
                           m_musicAvailable ? 1 : 0);
                BuildRows(cats3);
                m_homeLoaded = true;
                m_row = m_prevRow = 0;
                m_stackFrom = m_stackTo = 0;
                std::string names;
                for (size_t i = 0; i < m_rows.size(); ++i)
                {
                    char b[96];
                    _snprintf(b, sizeof(b) - 1, "%s%S(%d)", i ? " | " : "", m_rows[i].name.c_str(),
                              m_rows[i].loaded ? (int)m_rows[i].items.size() : -1);
                    b[sizeof(b) - 1] = '\0';
                    names += b;
                }
                Log::Write("HOME rows=%u in %lu ms: %s", (unsigned)m_rows.size(),
                           (unsigned long)(GetTickCount() - t0), names.c_str());
                // Progress audit (U2): once per Continue Watching load.
                for (size_t i = 0; i < m_rows.size(); ++i)
                {
                    if (m_rows[i].kind != ROW_RESUME) continue;
                    for (size_t k = 0; k < m_rows[i].items.size(); ++k)
                    {
                        const Jellyfin::Item& it = m_rows[i].items[k];
                        Log::Write("CW [%u] id=%s pos_ticks=%I64d run_ticks=%I64d pct=%d type=%s",
                                   (unsigned)k, it.id.c_str(), (__int64)it.viewOffsetMs * 10000,
                                   (__int64)it.durationMs * 10000,
                                   it.durationMs ? (int)(100.0 * it.viewOffsetMs / it.durationMs) : 0,
                                   it.type.c_str());
                    }
                }
                delete d;
                if (!m_rows.empty() && !m_rows[0].loaded) LoadRow(0, 0);
                if (m_rows.size() > 1 && !m_rows[1].loaded) LoadRow(1, 0);
            });
    }

    void Shell::InitRow(Row& r)
    {
        r.focus = 0;
        r.loading = r.failed = false;
        r.scrollFrom = r.scrollTo = 0;
        r.scrollStart = 0;
        r.bounceStart = 0;
        r.bounceDir = 0;
    }

    // Home rows in order: the categories, then the libraries in server order
    // (Live TV and Music where their libraries are, when Library Options turn
    // them on and the server has them), then Options. Rows that already
    // exist in old keep their items and focus.
    void Shell::BuildRows(const std::vector<Row>& old)
    {
        std::vector<Row> rows;
        for (size_t i = 0; i < old.size(); ++i)
            if (old[i].kind == ROW_RESUME || old[i].kind == ROW_NEXTUP || old[i].kind == ROW_LATEST)
                rows.push_back(old[i]);
        bool musicDone = false;
        for (size_t i = 0; i < m_sections.size(); ++i)
        {
            const Jellyfin::Item& lib = m_sections[i];
            Row row;
            row.total = 0;
            row.loaded = false;
            if (lib.collectionType == "livetv")
            {
                if (!m_settings.liveTv || !m_liveTvAvailable) continue;
                row.kind = ROW_LIVETV;
                row.name = lib.title;
                row.path = kChannels;
            }
            else if (lib.collectionType == "music")
            {
                // One Music row for every music library (Albums, Artists, Shuffle).
                if (!m_settings.music || musicDone) continue;
                musicDone = true;
                row.kind = ROW_MUSIC;
                row.name = L"Music";
                static const char* const ids[3] = { "albums", "artists", "shuffle" };
                static const wchar_t* const titles[3] = { L"Albums", L"Artists", L"Shuffle" };
                for (int k = 0; k < 3; ++k)
                {
                    Jellyfin::Item it;
                    it.type = "music";
                    it.id = ids[k];
                    it.title = titles[k];
                    row.items.push_back(it);
                }
                row.total = 3;
                row.loaded = true;
            }
            else
            {
                row.kind = ROW_LIBRARY;
                row.name = lib.title;          // exact server name, server order
                row.path = lib.key;
            }
            InitRow(row);
            for (size_t k = 0; k < old.size(); ++k)
                if (old[k].kind == row.kind && old[k].path == row.path && old[k].name == row.name) { row = old[k]; break; }
            rows.push_back(row);
        }
        Row opt;
        opt.kind = ROW_OPTIONS;
        opt.name = L"Options";
        static const char* const ids[5] = { "video", "audio", "library", "about", "signout" };
        static const wchar_t* const titles[5] = { L"Video", L"Audio", L"Library Options", L"About", L"Sign Out" };
        for (int k = 0; k < 5; ++k)
        {
            Jellyfin::Item it;
            it.type = "option";
            it.id = ids[k];
            it.title = titles[k];
            opt.items.push_back(it);
        }
        opt.total = 5;
        opt.loaded = true;
        InitRow(opt);
        for (size_t k = 0; k < old.size(); ++k)
            if (old[k].kind == ROW_OPTIONS) { opt.focus = old[k].focus; opt.scrollFrom = opt.scrollTo = (float)opt.focus; }
        rows.push_back(opt);
        m_rows.swap(rows);
    }

    void Shell::ReloadHomeCategories()
    {
        if (!m_api || !m_homeLoaded) return;
        for (size_t i = 0; i < m_rows.size(); ++i)
        {
            const RowKind k = m_rows[i].kind;
            if (k != ROW_RESUME && k != ROW_NEXTUP && k != ROW_LATEST) continue;
            if (m_rows[i].loading) continue;
            const int index = (int)i;
            const RowKind kind = m_rows[i].kind;
            Jellyfin::Result* r = new Jellyfin::Result;
            Jellyfin::Client* api = m_api;
            const std::string f = kFields;
            m_rows[i].loading = true;
            m_tasks.Post(
                [r, api, f, kind]()
                {
                    if (kind == ROW_RESUME) *r = api->Browse("/UserItems/Resume?MediaTypes=Video&" + f, 0, 40);
                    else if (kind == ROW_NEXTUP) *r = api->Browse("/Shows/NextUp?EnableRewatching=false&" + f, 0, 40);
                    else *r = api->Browse("/Items/Latest?Limit=40&IncludeItemTypes=Movie,Series,Episode&" + f);
                },
                [this, r, index]()
                {
                    if (index < (int)m_rows.size())
                    {
                        Row& row = m_rows[index];
                        row.loading = false;
                        if (r->ok)
                        {
                            row.items.swap(r->items);
                            row.total = (int)row.items.size();
                            row.focus = 0;   // the item just watched moves to the front
                            row.scrollFrom = row.scrollTo = (float)row.focus;
                            Log::Write("ROW %S refreshed: %d items", row.name.c_str(), row.total);
                            if (row.kind == ROW_RESUME)
                                for (size_t k = 0; k < row.items.size(); ++k)
                                    Log::Write("CW [%u] id=%s pos_ticks=%I64d run_ticks=%I64d pct=%d", (unsigned)k,
                                               row.items[k].id.c_str(), (__int64)row.items[k].viewOffsetMs * 10000,
                                               (__int64)row.items[k].durationMs * 10000,
                                               row.items[k].durationMs ? (int)(100.0 * row.items[k].viewOffsetMs /
                                                                                row.items[k].durationMs) : 0);
                        }
                    }
                    delete r;
                });
        }
    }

    void Shell::LoadRow(int index, int start)
    {
        if (index < 0 || index >= (int)m_rows.size()) return;
        Row& row = m_rows[index];
        if (row.loading || (row.kind != ROW_LIBRARY && row.kind != ROW_LIVETV)) return;
        if (row.loaded && (start >= row.total || start != (int)row.items.size())) return;
        row.loading = true;
        Jellyfin::Result* r = new Jellyfin::Result;
        Jellyfin::Client* api = m_api;
        const std::string path = row.path;
        const DWORD t0 = GetTickCount();
        m_tasks.Post(
            [r, api, path, start]() { *r = api->Browse(path, start, kPage); },
            [this, r, index, start, t0]()
            {
                if (index < (int)m_rows.size())
                {
                    Row& row = m_rows[index];
                    row.loading = false;
                    if (!r->ok) { row.failed = true; Log::Write("ROW %S failed: %s", row.name.c_str(), r->error.c_str()); }
                    else if (start == (int)row.items.size())
                    {
                        row.items.insert(row.items.end(), r->items.begin(), r->items.end());
                        row.total = r->total;
                        row.loaded = true;
                        row.failed = false;
                        Log::Write("ROW %S page %d: +%u = %u of %d in %lu ms", row.name.c_str(), start,
                                   (unsigned)r->items.size(), (unsigned)row.items.size(), row.total,
                                   (unsigned long)(GetTickCount() - t0));
                    }
                }
                delete r;
            });
    }

    void Shell::OpenList(Jellyfin::Item parent)   // by value: callers pass list elements
    {
        List l;
        l.parent = parent;
        if (parent.type == "season")
        {
            l.title = parent.grandparentTitle.empty() ? parent.title : parent.grandparentTitle;
            l.header = parent.title;
        }
        else if (parent.type == "musiclist")
        {
            l.title = L"Music";
            l.header = parent.title;           // Albums / Artists
        }
        else if (parent.type == "artist")
        {
            // AlbumArtistIds (ItemsController) instead of ParentId: an artist
            // is not the folder its albums live in.
            l.parent.key = "/Items?AlbumArtistIds=" + parent.id + "&IncludeItemTypes=MusicAlbum&Recursive=true"
                           "&SortBy=ProductionYear,SortName&SortOrder=Ascending&" + kMusicFields;
            l.title = parent.title;
            l.header = L"Albums";
        }
        else if (parent.type == "album")
        {
            l.title = parent.title;
            l.header = L"Songs";
        }
        else
        {
            l.title = parent.title;
            l.header = parent.type == "show" ? L"Seasons" : L"Items";
        }
        l.total = 0;
        l.focus = l.top = 0;
        l.loading = l.failed = false;
        l.viewFrom = l.viewTo = 0;
        l.viewStart = 0;
        l.gen = ++m_gen;
        m_lists.push_back(l);
        m_screen = LIST;
        m_focusSince = GetTickCount();
        Log::Write("LIST open %s '%S' (%s)", parent.type.c_str(), parent.title.c_str(), parent.id.c_str());
        LoadListPage(0);
    }

    void Shell::LoadListPage(int start)
    {
        if (m_lists.empty() || !m_api) return;
        List& l = m_lists.back();
        if (l.loading) return;
        l.loading = true;
        Jellyfin::Result* r = new Jellyfin::Result;
        Jellyfin::Client* api = m_api;
        const Jellyfin::Item parent = l.parent;
        const int gen = l.gen;
        const DWORD t0 = GetTickCount();
        m_tasks.Post(
            [r, api, parent, start]() { *r = api->Children(parent, start, 50); },
            [this, r, gen, start, t0]()
            {
                for (size_t i = 0; i < m_lists.size(); ++i)
                {
                    List& l = m_lists[i];
                    if (l.gen != gen) continue;
                    l.loading = false;
                    if (!r->ok) { l.failed = true; break; }
                    if (start == 0) l.items.clear();
                    if (start == (int)l.items.size())
                        l.items.insert(l.items.end(), r->items.begin(), r->items.end());
                    l.total = r->total;
                    if (l.focus >= (int)l.items.size()) l.focus = l.items.empty() ? 0 : (int)l.items.size() - 1;
                    if (start == 0 && l.parent.type == "season")
                    {
                        // Start on the first unwatched episode, like Next Up.
                        for (size_t k = 0; k < l.items.size(); ++k)
                            if (!l.items[k].played) { l.focus = (int)k; break; }
                        l.viewFrom = l.viewTo = (float)(l.focus > 2 ? l.focus - 2 : 0);
                    }
                    Log::Write("LIST page %d: +%u = %u of %d in %lu ms", start, (unsigned)r->items.size(),
                               (unsigned)l.items.size(), l.total, (unsigned long)(GetTickCount() - t0));
                }
                delete r;
            });
    }

    void Shell::OpenDetails(const Jellyfin::Item& item)
    {
        if (m_screen != DETAILS) m_detailsFromList = m_screen == LIST;   // a refresh keeps the way back
        m_screen = DETAILS;
        m_details.item = item;
        m_details.loading = true;
        m_details.loaded = false;
        m_details.audio.clear();
        m_details.subs.clear();
        m_details.video.clear();
        m_details.overview.clear();
        m_details.scroll = 0;
        m_details.button = 0;
        m_details.audioSel = 0;
        m_details.subSel = -1;
        m_details.tracksTouched = false;
        m_details.gen = ++m_gen;
        m_focusSince = GetTickCount();
        DetailsData* d = new DetailsData;
        Jellyfin::Client* api = m_api;
        const std::string id = item.id;
        const int gen = m_details.gen;
        m_tasks.Post(
            [d, api, id]()
            {
                d->item = api->Details(id);
                d->streamsOk = false;
                // MediaStreams: field names checked against Jellyfin's
                // MediaBrowser.Model/Entities/MediaStream.cs (master) and
                // logged from the live server below.
                Http::Response resp = Http::Get(api->Base() + "/Items/" + id + "?userId=" + api->UserId() +
                                                "&Fields=MediaStreams", api->Headers());
                Json::Value j;
                std::string err;
                if (resp.status != 200 || !Json::Parse(resp.body, j, err)) return;
                const Json::Value& streams = j["MediaStreams"];
                for (size_t i = 0; i < streams.Size(); ++i)
                {
                    const Json::Value& s = streams[i];
                    const std::string type = s["Type"].Str();
                    if (type == "Video" && d->video.empty())
                    {
                        std::string codec = s["Codec"].Str();
                        for (size_t c = 0; c < codec.size(); ++c) codec[c] = (char)toupper((unsigned char)codec[c]);
                        std::string range = s["VideoRangeType"].Str();
                        if (range.empty()) range = s["VideoRange"].Str();
                        double fps = s["RealFrameRate"].Num();
                        if (fps <= 0) fps = s["AverageFrameRate"].Num();
                        char b[160];
                        _snprintf(b, sizeof(b) - 1, "%dx%d \xC2\xB7 %s \xC2\xB7 %s \xC2\xB7 %.1f Mbps \xC2\xB7 %.3g fps",
                                  s["Width"].Int(), s["Height"].Int(), codec.c_str(),
                                  range.empty() ? "SDR" : range.c_str(), s["BitRate"].Num() / 1000000.0, fps);
                        b[sizeof(b) - 1] = '\0';
                        d->video = xf::Fonts::FromUtf8(b);
                    }
                    else if (type == "Audio" || type == "Subtitle")
                    {
                        Track t = { s["DisplayTitle"].WStr(), s["IsDefault"].Bool(), s["Index"].Int(-1) };
                        (type == "Audio" ? d->audio : d->subs).push_back(t);
                    }
                }
                d->streamsOk = true;
            },
            [this, d, gen]()
            {
                if (gen == m_details.gen)
                {
                    m_details.loading = false;
                    m_details.loaded = true;
                    if (d->item.ok && !d->item.items.empty())
                    {
                        // Keep list-specific fields (series poster) and take the full record.
                        const Jellyfin::Item old = m_details.item;
                        m_details.item = d->item.items[0];
                        if (m_details.item.grandparentThumb.empty()) m_details.item.grandparentThumb = old.grandparentThumb;
                    }
                    m_details.audio = d->audio;
                    m_details.subs = d->subs;
                    // Start on what the server would pick: its default audio, and the
                    // default subtitle only when Options > Subtitles is on.
                    for (size_t i = 0; i < m_details.audio.size(); ++i)
                        if (m_details.audio[i].isDefault) { m_details.audioSel = (int)i; break; }
                    if (m_settings.subtitles)
                        for (size_t i = 0; i < m_details.subs.size(); ++i)
                            if (m_details.subs[i].isDefault) { m_details.subSel = (int)i; break; }
                    m_details.video = d->video;
                    m_fonts.Wrap(m_details.item.summary.c_str(), 15, xf::Regular, 516, m_details.overview);
                    char video[160];
                    _snprintf(video, sizeof(video) - 1, "%S", m_details.video.c_str());
                    video[sizeof(video) - 1] = '\0';
                    Log::Write("DETAILS %s '%S' streams=%d video=[%s] audio=%u subs=%u overview_lines=%u",
                               m_details.item.id.c_str(), m_details.item.title.c_str(), d->streamsOk ? 1 : 0,
                               video, (unsigned)m_details.audio.size(), (unsigned)m_details.subs.size(),
                               (unsigned)m_details.overview.size());
                }
                delete d;
            });
    }

    void Shell::Activate(const Jellyfin::Item& item)
    {
        if (item.type == "channel") { Play(item, 0.0); return; }   // Live TV: straight to the channel
        if (item.type == "track")
        {
            // A song in a list: the list is the queue, starting here.
            if (m_screen == LIST && !m_lists.empty()) PlayQueue(m_lists.back().items, m_lists.back().focus);
            return;
        }
        if (item.type == "music" && item.id == "shuffle") { OpenMusic("shuffle"); return; }
        if (item.type != "option" && item.type != "music" && item.type != "artist" && !item.Playable() &&
            !item.browsable && item.key.empty())
            return;
        const Jellyfin::Item copy = item;   // the row may change before the action runs
        Transition([this, copy]()
                   {
                       if (copy.type == "option") OpenOptions(copy.id);
                       else if (copy.type == "music") OpenMusic(copy.id);
                       else if (copy.Playable()) OpenDetails(copy);
                       else OpenList(copy);
                   }, GetTickCount());
    }

    // ------------------------------------------------------------------ music

    bool Shell::IsMusicList(const List& l)
    {
        return l.parent.type == "musiclist" || l.parent.type == "artist" || l.parent.type == "album";
    }

    std::string Shell::MusicArt(const Jellyfin::Item& it)
    {
        return it.thumb.empty() ? it.parentThumb : it.thumb;   // songs: their album's cover
    }

    void Shell::OpenMusic(const std::string& which)
    {
        if (!m_api) return;
        if (which == "shuffle")
        {
            // ItemsController: IncludeItemTypes=Audio, Recursive, SortBy=Random.
            Jellyfin::Result* r = new Jellyfin::Result;
            Jellyfin::Client* api = m_api;
            m_tasks.Post([r, api]()
                         { *r = api->Browse(std::string("/Items?IncludeItemTypes=Audio&Recursive=true&SortBy=Random&Limit=100&") +
                                            kMusicFields); },
                         [this, r]()
                         {
                             Log::Write("MUSIC shuffle ok=%d songs=%u", r->ok ? 1 : 0, (unsigned)r->items.size());
                             if (r->ok && !r->items.empty()) PlayQueue(r->items, 0);
                             else QueueNotification(L"XenonFin: no songs found");
                             delete r;
                         });
            return;
        }
        Jellyfin::Item p;
        p.type = "musiclist";
        p.id = which;
        p.title = which == "artists" ? L"Artists" : L"Albums";
        p.key = which == "artists"
            ? std::string("/Artists/AlbumArtists?SortBy=SortName&SortOrder=Ascending&") + kMusicFields
            : std::string("/Items?IncludeItemTypes=MusicAlbum&Recursive=true&SortBy=SortName&SortOrder=Ascending&") + kMusicFields;
        OpenList(p);
    }

    void Shell::PlayQueue(const std::vector<Jellyfin::Item>& queue, int start)
    {
        if (start < 0 || start >= (int)queue.size()) return;
        m_queue = queue;
        m_queuePos = start;
        m_musFocus = 0;
        Log::Write("MUSIC queue %u songs from %d", (unsigned)m_queue.size(), start);
        Play(m_queue[start], 0.0);
    }

    void Shell::PlayList(const Jellyfin::Item& parent, int start)
    {
        if (!m_api) return;
        Jellyfin::Result* r = new Jellyfin::Result;
        Jellyfin::Client* api = m_api;
        Jellyfin::Item p = parent;
        if (p.type == "artist")   // every album's songs, newest album last
            p.key = "/Items?AlbumArtistIds=" + p.id + "&IncludeItemTypes=Audio&Recursive=true"
                    "&SortBy=ProductionYear,Album,ParentIndexNumber,IndexNumber&SortOrder=Ascending&" + kMusicFields;
        m_tasks.Post([r, api, p]() { *r = api->Children(p, 0, 200); },
                     [this, r, start]()
                     {
                         if (r->ok && !r->items.empty()) PlayQueue(r->items, start < (int)r->items.size() ? start : 0);
                         Log::Write("MUSIC list ok=%d songs=%u", r->ok ? 1 : 0, (unsigned)r->items.size());
                         delete r;
                     });
    }

    bool Shell::MusicNext(int dir)
    {
        if (!m_music || m_queue.empty()) return false;
        const int next = m_queuePos + dir;
        if (next < 0 || next >= (int)m_queue.size()) return false;
        m_queuePos = next;
        Play(m_queue[next], 0.0);
        return true;
    }

    void Shell::Transition(const std::function<void()>& action, DWORD now)
    {
        if (m_transPending) return;
        m_transAction = action;
        m_transPending = true;
        m_transStart = now;
    }

    float Shell::TransitionAlpha(DWORD now) const
    {
        if (m_transPending)
        {
            const float a = 1 - (now - m_transStart) / 120.0f;
            return a < 0 ? 0 : a;
        }
        if (m_transIn && now - m_transIn < 150) return (now - m_transIn) / 150.0f;
        return 1;
    }

    void Shell::Play(const Jellyfin::Item& item, double from, int audioIndex, int subtitleIndex)
    {
        const bool live = item.type == "channel", track = item.type == "track";
        if (!m_host || (!item.Playable() && !live && !track)) return;
        m_live = live;
        m_music = track;
        if (!track) m_queue.clear();
        m_nowPlaying = item;
        m_trackSince = GetTickCount();
        Log::Write("NXE PLAY %s %s '%s' from %.1f audio=%d subs=%d", item.type.c_str(), item.id.c_str(),
                   Ascii(item.title).c_str(), from, audioIndex, subtitleIndex);
        if (live || track)
        {
            // No episodes or track choice; Live TV controls start on Stop.
            ++m_pGen;
            m_pEpisodes.clear();
            m_pAudio.clear();
            m_pSubs.clear();
            m_ctrlOpen = false;
            m_ctrlFocus = live ? 3 : 0;
        }
        else LoadPlayContext(item, audioIndex, subtitleIndex);
        m_host->PlayItem(item, from, audioIndex, subtitleIndex);
    }

    void Shell::PlayDetails(double from)
    {
        // Untouched tracks: -1/-1, so the server default and the Options
        // subtitle setting apply exactly as from the home screen (A7).
        const Details& d = m_details;
        int audio = -1, subs = -1;
        if (d.tracksTouched)
        {
            if (d.audioSel >= 0 && d.audioSel < (int)d.audio.size()) audio = d.audio[d.audioSel].index;
            subs = d.subSel >= 0 && d.subSel < (int)d.subs.size() ? d.subs[d.subSel].index : Jellyfin::SUBS_OFF;
        }
        Play(d.item, from, audio, subs);
    }

    std::wstring Shell::TrackValue(bool audio) const
    {
        const Details& d = m_details;
        if (!d.loaded) return L"\x2026";
        if (audio)
        {
            if (d.audio.empty()) return L"None";
            std::wstring s = d.audio[d.audioSel].text;
            if (d.audio.size() > 1) s += L"  (" + Num(d.audioSel + 1) + L" of " + Num((int)d.audio.size()) + L")";
            return s;
        }
        if (d.subs.empty()) return L"None";
        if (d.subSel < 0) return L"Off";
        return d.subs[d.subSel].text + L"  (" + Num(d.subSel + 1) + L" of " + Num((int)d.subs.size()) + L")";
    }

    void Shell::OnPlaybackEnded()
    {
        m_live = m_music = false;
        m_queue.clear();
        m_images.SetPaused(false);
        ReloadHomeCategories();
        if (m_screen == DETAILS) OpenDetails(m_details.item);
        if (!m_lists.empty() && m_lists.back().parent.type == "season")
        {
            m_lists.back().loading = false;
            LoadListPage(0);
        }
    }

    // ----------------------------------------------------------------- input

    WORD Shell::Repeat(WORD held, DWORD now)
    {
        // Held D-pad: 400 ms delay, then a step every 150 ms (U3).
        const WORD dirs = held & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN |
                                  XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT);
        if (dirs != m_repDir) { m_repDir = dirs; m_repStart = m_repLast = now; return 0; }
        if (dirs && now - m_repStart >= 400 && now - m_repLast >= 150) { m_repLast = now; return dirs; }
        return 0;
    }

    void Shell::Update(WORD pressed, WORD held, DWORD now)
    {
        const WORD rep = Repeat(held, now);
        if (m_kb || m_kbPending) { PollKeyboard(); return; }   // the system keyboard has the input
        if (m_transPending)
        {
            // Fading out: no input; at 120 ms the new screen takes over and fades in.
            if (now - m_transStart < 120) return;
            m_transPending = false;
            m_prevBackdrop = m_lastBackdrop;
            m_transIn = now;
            m_focusSince = now;
            std::function<void()> action;
            action.swap(m_transAction);
            if (action) action();
            Log::Write("NXE FADE -> screen %d", (int)m_screen);
            return;
        }
        if (m_confirm) ConfirmInput(pressed, rep);
        else if (m_screen == HOME) HomeInput(pressed, rep, now);
        else if (m_screen == LIST) ListInput(pressed, rep, now);
        else if (m_screen == DETAILS) DetailsInput(pressed, rep, now);
        else if (m_screen == OPTIONS) OptionsInput(pressed, rep, now);
        else if (m_screen == ABOUT) AboutInput(pressed);
        else if (m_screen == CALIBRATE) CalibrateInput(pressed, held, now);
        else if (m_screen == SIGNED_OUT) SignedOutInput(pressed);
        else if (m_screen == LOGIN) LoginInput(pressed, rep, now);
    }

    void Shell::HomeInput(WORD pressed, WORD rep, DWORD now)
    {
        if (!m_homeLoaded)
        {
            if ((pressed & XINPUT_GAMEPAD_A) && !m_homeLoading) LoadHome();
            return;
        }
        if (m_rows.empty()) return;
        const WORD keys = pressed | rep;
        // Up moves to the row shown above the focused name (DECISIONS).
        int dRow = 0;
        if (keys & XINPUT_GAMEPAD_DPAD_UP) dRow = 1;
        if (keys & XINPUT_GAMEPAD_DPAD_DOWN) dRow = -1;
        if (dRow)
        {
            const int next = m_row + dRow;
            if (next >= 0 && next < (int)m_rows.size())
            {
                m_stackFrom = Tween(m_stackFrom, m_stackTo, m_stackStart, now, 220);
                m_stackTo = (float)next;
                m_stackStart = now;
                m_prevRow = m_row;
                m_row = next;
                m_rowChange = now;
                m_focusSince = now;
                if (!m_rows[next].loaded) LoadRow(next, 0);
                if (next + 1 < (int)m_rows.size() && !m_rows[next + 1].loaded) LoadRow(next + 1, 0);
                m_images.DropQueued();   // the old row's prefetches
            }
            return;
        }
        Row& row = m_rows[m_row];
        const int count = (int)row.items.size();
        int d = 0;
        if (keys & XINPUT_GAMEPAD_DPAD_RIGHT) d = 1;
        if (keys & XINPUT_GAMEPAD_DPAD_LEFT) d = -1;
        if (d && count)
        {
            const int next = row.focus + d;
            if (next < 0 || next >= count)
            { row.bounceStart = now; row.bounceDir = -d; }   // small bounce at the ends
            else
            {
                row.scrollFrom = Tween(row.scrollFrom, row.scrollTo, row.scrollStart, now, 220);
                row.scrollTo = (float)next;
                row.scrollStart = now;
                row.focus = next;
                m_focusSince = now;
                if ((row.kind == ROW_LIBRARY || row.kind == ROW_LIVETV) && next + 8 >= count && count < row.total)
                    LoadRow(m_row, count);
            }
        }
        if (!count) return;
        const Jellyfin::Item& it = row.items[row.focus];
        if (pressed & XINPUT_GAMEPAD_A) Activate(it);
        else if ((pressed & XINPUT_GAMEPAD_Y) && it.type == "channel") Play(it, 0.0);
        else if ((pressed & XINPUT_GAMEPAD_Y) && it.type == "music" && it.id == "shuffle") OpenMusic("shuffle");
        else if ((pressed & XINPUT_GAMEPAD_Y) && it.Playable())
            Play(it, it.viewOffsetMs > 0 ? it.viewOffsetMs / 1000.0 : 0.0);
    }

    void Shell::ListInput(WORD pressed, WORD rep, DWORD now)
    {
        List& l = m_lists.back();
        const WORD keys = pressed | rep;
        const int count = (int)l.items.size();
        if (pressed & XINPUT_GAMEPAD_B)
        {
            Transition([this]()
                       {
                           m_lists.pop_back();
                           m_screen = m_lists.empty() ? HOME : LIST;
                       }, now);
            return;
        }
        int d = 0;
        if (keys & XINPUT_GAMEPAD_DPAD_DOWN) d = 1;
        if (keys & XINPUT_GAMEPAD_DPAD_UP) d = -1;
        if (keys & XINPUT_GAMEPAD_RIGHT_SHOULDER) d = 6;
        if (keys & XINPUT_GAMEPAD_LEFT_SHOULDER) d = -6;
        if (d && count)
        {
            int next = l.focus + d;
            if (next < 0) next = 0;
            if (next >= count) next = count - 1;
            if (next != l.focus)
            {
                l.focus = next;
                m_focusSince = now;
                const int visible = 6;
                float top = l.viewTo;
                if (next < top + 1) top = (float)(next - 1);
                if (next > top + visible - 2) top = (float)(next - visible + 2);
                if (top > count - visible) top = (float)(count - visible);
                if (top < 0) top = 0;
                if (top != l.viewTo)
                {
                    l.viewFrom = Tween(l.viewFrom, l.viewTo, l.viewStart, now, 220);
                    l.viewTo = top;
                    l.viewStart = now;
                }
                if (next + 10 >= count && count < l.total) LoadListPage(count);
            }
        }
        if (!count) return;
        const Jellyfin::Item& it = l.items[l.focus];
        if (pressed & XINPUT_GAMEPAD_A) Activate(it);
        else if ((pressed & XINPUT_GAMEPAD_Y) && it.type == "track") PlayQueue(l.items, l.focus);
        else if ((pressed & XINPUT_GAMEPAD_Y) && (it.type == "album" || it.type == "artist")) PlayList(it, 0);
        else if ((pressed & XINPUT_GAMEPAD_Y) && it.Playable())
            Play(it, it.viewOffsetMs > 0 ? it.viewOffsetMs / 1000.0 : 0.0);
    }

    void Shell::DetailsInput(WORD pressed, WORD rep, DWORD now)
    {
        Details& d = m_details;
        const WORD keys = pressed | rep;
        if (pressed & XINPUT_GAMEPAD_B)
        {
            Transition([this]() { m_screen = m_detailsFromList && !m_lists.empty() ? LIST : HOME; }, now);
            return;
        }
        const bool resume = d.item.viewOffsetMs > 0;
        const int buttons = resume ? 3 : 2;   // [Resume], Play from beginning, Mark watched
        // Then the track rows (A7): audio when there is a choice, subtitles when any.
        const int rowAudio = d.audio.size() > 1 ? buttons : -1;
        const int rowSubs = d.subs.empty() ? -1 : buttons + (rowAudio >= 0 ? 1 : 0);
        const int last = rowSubs >= 0 ? rowSubs : rowAudio >= 0 ? rowAudio : buttons - 1;
        const int overviewMax = (int)d.overview.size() - 5;
        if (keys & XINPUT_GAMEPAD_DPAD_DOWN)
        {
            if (d.button < last) d.button++;
            else if (d.scroll < overviewMax) d.scroll++;   // then the description scrolls
        }
        if (keys & XINPUT_GAMEPAD_DPAD_UP)
        {
            if (d.scroll > 0) d.scroll--;
            else if (d.button > 0) d.button--;
        }
        int dir = 0;
        if (keys & XINPUT_GAMEPAD_DPAD_RIGHT) dir = 1;
        if (keys & XINPUT_GAMEPAD_DPAD_LEFT) dir = -1;
        if ((pressed & XINPUT_GAMEPAD_A) && d.button >= buttons) dir = 1;
        if (dir && d.scroll == 0 && (d.button == rowAudio || d.button == rowSubs))
        {
            if (d.button == rowAudio)
                d.audioSel = (d.audioSel + dir + (int)d.audio.size()) % (int)d.audio.size();
            else
            {
                const int n = (int)d.subs.size() + 1;   // Off + every track
                d.subSel = ((d.subSel + 1 + dir + n) % n) - 1;
            }
            d.tracksTouched = true;
            Log::Write("TRACKS audio=%d subs=%d", d.audioSel >= 0 && d.audioSel < (int)d.audio.size() ?
                       d.audio[d.audioSel].index : -1, d.subSel >= 0 ? d.subs[d.subSel].index : -2);
            return;
        }
        if (pressed & XINPUT_GAMEPAD_Y) PlayDetails(resume ? d.item.viewOffsetMs / 1000.0 : 0.0);
        if ((pressed & XINPUT_GAMEPAD_A) && d.button < buttons)
        {
            const int action = resume ? d.button : d.button + 1;
            if (action == 0) PlayDetails(d.item.viewOffsetMs / 1000.0);
            else if (action == 1) PlayDetails(0.0);
            else if (m_api)
            {
                const bool watched = !d.item.played;
                d.item.played = watched;
                if (watched) d.item.viewOffsetMs = 0;
                Jellyfin::Client* api = m_api;
                const std::string id = d.item.id;
                m_tasks.Post([api, id, watched]() { api->SetWatched(id, watched); },
                             [this]() { ReloadHomeCategories(); });
                Log::Write("MARK %s watched=%d", id.c_str(), watched ? 1 : 0);
                if (d.button >= (d.item.viewOffsetMs > 0 ? 3 : 2)) d.button = 1;
            }
        }
    }

    // --------------------------------------------------------------- drawing

    void Shell::Pump(DWORD now)
    {
        m_tasks.Pump(4);
        m_images.Pump(now);
        if (m_screen == LOGIN) PollQuickConnect(now);
        if (m_wsCheckTick && (int)(now - m_wsCheckTick) >= 0 && m_api && m_host)
        {
            m_wsCheckTick = 0;
            Jellyfin::Client* api = m_api;
            const std::string device = m_host->DeviceId();
            std::string* body = new std::string;
            m_tasks.Post([api, device, body]()
                         { *body = Http::Get(api->Base() + "/Sessions?deviceId=" + Http::Escape(device), api->Headers(), 5000).body; },
                         [body]()
                         {
                             Json::Value j;
                             std::string err;
                             const bool ok = Json::Parse(*body, j, err);
                             Log::Write("WS session check: parsed=%d remote_control=%d commands=%u", ok ? 1 : 0,
                                        ok && j[0]["SupportsRemoteControl"].Bool() ? 1 : 0,
                                        ok ? (unsigned)j[0]["SupportedCommands"].Size() : 0u);
                             delete body;
                         });
        }
        {
            xf::ServerSocket::Message msg;
            if (m_socket.Pop(msg) && msg.kind == "playstate")
            {
                // Dashboard play/pause/stop for this session (the app knows the player).
                if (m_host) m_host->RemoteCommand(msg.text);
            }
            else if (!msg.kind.empty())
            {
                // Dashboard "Send message": header (usually "Message from server") and text.
                std::wstring text = Wide(msg.text);
                if (!msg.header.empty() && msg.header != "Message from server" && msg.header != "Message from Server")
                    text = Wide(msg.header) + L": " + text;
                if (text.size() > 120) text = text.substr(0, 117) + L"...";
                const bool shown = QueueNotification(text);
                Log::Write("WS DisplayMessage %u chars -> notification %s", (unsigned)text.size(), shown ? "queued" : "unavailable");
            }
        }
        if (m_notify)
        {
            DWORD id = 0;
            ULONG_PTR param = 0;
            while (XNotifyGetNext(m_notify, 0, &id, &param))
                Log::Write("NOTIFY id=0x%08lX param=0x%08lX%s", (unsigned long)id, (unsigned long)param,
                           id == XN_SYS_UI ? (param ? " (guide/system UI open)" : " (system UI closed)") : "");
        }
        if (m_frameTick)
        {
            const DWORD dt = now - m_frameTick;
            m_frameSum += dt;
            if (dt > m_frameMax) m_frameMax = dt;
            ++m_frames;
        }
        m_frameTick = now;
        static DWORD s_log = 0;
        if (now - s_log >= 1000 && m_frames && !m_playing)
        {
            static const char* const names[8] = { "home", "list", "details", "options", "about", "edges",
                                                  "signed_out", "login" };
            Log::Write("UI FRAME avg=%.1f ms max=%lu ms frames=%d screen=%s", (float)m_frameSum / m_frames,
                       (unsigned long)m_frameMax, m_frames, names[m_screen]);
            s_log = now;
            m_frameSum = m_frameMax = 0;
            m_frames = 0;
        }
    }

    void Shell::DrawBackground()
    {
        // Full screen (behind the overscan too); the horizon and the floor
        // light follow the safe-area content so posters still stand on it.
        UseFull();
        const float hz = FullY(kHorizon), mid = FullY(396), pool = FullY(420);
        gfx::VGradient(0, 0, 640, hz, kSkyTop, kSkyHorizon);
        gfx::Blob(330, FullY(150), 420, 150, 0x1E6A7884);  // soft glow behind the posters
        gfx::VGradient(0, hz, 640, mid - hz, kFloorTop, kFloorMid);
        gfx::VGradient(0, mid, 640, 480 - mid, kFloorMid, kFloorBottom);
        gfx::Blob(250, pool, 470, 100, 0x48D8DCDE);        // light pool under the info line and legend
        gfx::HGradient(0, hz, 110, 480 - hz, 0x40000000, 0x00000000);   // edge vignette
        gfx::HGradient(500, hz, 140, 480 - hz, 0x00000000, 0x48000000);
        gfx::Rect(0, hz, 640, 1, 0x40FFFFFF);              // horizon highlight
        UseSafe();
    }

    void Shell::DrawButton(int which, float x, float y, float d, float alpha)
    {
        if (m_buttons[which])
        {
            gfx::Image(m_buttons[which], x, y, d, d, Gray(1, alpha), Gray(1, alpha));
            return;
        }
        // Procedural fallback (no private images): NXE colours + letter.
        static const DWORD top[4] = { 0xFF8BD650, 0xFFF0605A, 0xFF5A9EF0, 0xFFF5D45A };
        static const DWORD bottom[4] = { 0xFF2E8A10, 0xFFA8180E, 0xFF1A50A8, 0xFFB88A10 };
        static const wchar_t* const letters[4] = { L"A", L"B", L"X", L"Y" };
        gfx::RoundRect(x, y, d, d, d * 0.5f, Alpha(top[which], alpha), Alpha(bottom[which], alpha));
        const float size = d * 0.7f;
        const float w = m_fonts.Width(letters[which], size, xf::Bold);
        m_fonts.Draw(letters[which], x + (d - w) * 0.5f, y + (d - m_fonts.LineHeight(size, xf::Bold)) * 0.5f,
                     size, xf::Bold, Alpha(kWhite, alpha));
    }

    float Shell::DrawLegend(bool a, bool b, bool y, const wchar_t* aText, const wchar_t* yText, bool x,
                           const wchar_t* xText)
    {
        const DWORD color = OnFloor() ? kFloorText : kWhite;
        const DWORD shadow = OnFloor() ? 0 : kShadow;
        float px = 34;
        const float py = 436, d = 20;
        struct E { bool on; int b; const wchar_t* t; };
        E e[4] = { { a, 0, aText }, { b, 1, L"Back" }, { y, 3, yText }, { x, 2, xText } };
        for (int i = 0; i < 4; ++i)
        {
            if (!e[i].on || !e[i].t) continue;
            DrawButton(e[i].b, px, py, d);
            px += d + 6;
            px += m_fonts.Draw(e[i].t, px, py + 1, 16, xf::Regular, color, 0, shadow) + 18;
        }
        return px;
    }

    float Shell::DrawSymbolHint(float px, const wchar_t* glyphs, const wchar_t* text)
    {
        // Controller glyphs from the XDK Convection Symbol font (LB 0x5F, RB 0x60,
        // Back 0x3C, Start 0x3E); skipped when the private pack is missing.
        if (!m_symbols.Ready()) return px;
        const bool home = OnFloor();
        const DWORD color = home ? kFloorText : kWhite;
        const DWORD shadow = home ? 0 : kShadow;
        px += m_symbols.Draw(glyphs, px, 434, 24, xf::Regular, color, 0, shadow) + 6;
        return px + m_fonts.Draw(text, px, 437, 16, xf::Regular, color, 0, shadow) + 18;
    }

    void Shell::DrawSphere(DWORD now)
    {
        // Ripple rings on the floor (NXE), then the sphere. Never fades.
        struct KeepAlpha { float a; KeepAlpha() : a(gfx::GetAlpha()) { gfx::SetAlpha(1); } ~KeepAlpha() { gfx::SetAlpha(a); } } keep;
        const float cx = 580, cy = 448;
        for (int i = 0; i < 3; ++i)
        {
            const float t = (float)((now + i * 1100) % 3300) / 3300.0f;
            gfx::Ring(cx, cy, 30 + t * 80, 8 + t * 22, Alpha(0x60404850, 1 - t));
        }
        if (m_sphere)
        {
            gfx::Image(m_sphere, cx - 21, cy - 42, 42, 42);
            return;
        }
        gfx::Blob(cx, cy - 2, 30, 7, 0x50000000);                     // contact shadow
        gfx::RoundRect(cx - 19, cy - 40, 38, 38, 19, 0xFFF4F6F7, 0xFF7E878E);
        gfx::RoundRect(cx - 14, cy - 37, 28, 15, 7.5f, 0x90FFFFFF, 0x10FFFFFF); // gloss
        gfx::Ring(cx, cy - 21, 15, 15, 0xFF5DB52C);                   // green rim accent
    }

    void Shell::DrawTopRight(const wchar_t* left, const wchar_t* right)
    {
        const float rw = m_fonts.Width(right, 24, xf::Medium);
        const float lw = m_fonts.Width(left, 19, xf::Regular);
        const float x = 606 - rw;
        m_fonts.Draw(right, x, 30, 24, xf::Medium, kWhite, 0, kShadow);
        m_fonts.Draw(left, x - lw - 7, 34, 19, xf::Regular, 0xFFB4BCC2, 0, kShadow);
    }

    void Shell::DrawPoster(const Jellyfin::Item& it, bool progress, float x, float yCenter, float w, float h,
                           float alpha, float bright)
    {
        if (alpha <= 0.01f || x > 640 || x + w < 0) return;
        const float y = yCenter - h * 0.5f;
        const std::string path = PosterPath(it);
        IDirect3DTexture9* tex = m_images.Get(path, kPosterW, kPosterH, 0);
        // Soft shadow, then the poster (or a neutral placeholder, no text).
        gfx::Blob(x + w * 0.5f, y + h + 2, w * 0.62f, 6, Alpha(0x60000000, alpha));
        const float r = PosterRadius(w);   // NXE: slightly rounded corners
        if (tex)
        {
            gfx::RoundImage(tex, x, y, w, h, r, Gray(bright, alpha), Gray(bright, alpha));
            // Floor reflection: flipped, fading out (its top corners match the poster's bottom).
            gfx::RoundImage(tex, x, y + h + 1, w, h * 0.32f, r, Gray(bright, alpha * 0.22f), Gray(bright, 0),
                            0, 1, 1, 0.68f);
        }
        else
        {
            gfx::RoundRect(x, y, w, h, r, Alpha(Mix(0xFF4A525A, 0xFF000000, 1 - bright), alpha),
                           Alpha(Mix(0xFF262C32, 0xFF000000, 1 - bright), alpha));
            gfx::VGradient(x + r, y, w - 2 * r, 1, Alpha(0x30FFFFFF, alpha), Alpha(0x30FFFFFF, alpha));
            gfx::RoundRect(x, y + h + 1, w, h * 0.32f, r, Alpha(0x30262C32, alpha), 0x00262C32);
        }
        if (progress && it.durationMs > 0 && it.viewOffsetMs > 0)
        {
            // Real PlaybackPositionTicks / RunTimeTicks (Continue Watching only).
            const float pct = Clamp01((float)it.viewOffsetMs / it.durationMs);
            const float bx = x + w * 0.07f, bw = w * 0.86f, bh = w > 120 ? 8.0f : 6.0f;
            const float by = y + h - bh - w * 0.06f;
            gfx::RoundRect(bx - 1, by - 1, bw + 2, bh + 2, bh * 0.5f + 1, Alpha(0xC0000000, alpha));
            gfx::RoundRect(bx, by, bw, bh, bh * 0.5f, Alpha(kTrack, alpha));
            if (pct > 0.02f)
                gfx::RoundRect(bx, by, bw * pct, bh, bh * 0.5f, Alpha(kFillTop, alpha), Alpha(kFillBottom, alpha));
        }
    }

    std::wstring Shell::Duration(int ms)
    {
        const int min = (ms + 30000) / 60000;
        wchar_t b[32];
        if (min >= 60) swprintf_s(b, L"%dh %dm", min / 60, min % 60);
        else swprintf_s(b, L"%d min", min);
        return b;
    }

    std::wstring Shell::InfoLine(const Jellyfin::Item& it, int index, int total) const
    {
        // "1 of 11 | Title | Season 1 | Episode 4 | TV-14" (concept_home_4x3.png)
        std::wstring s = Num(index + 1) + L" of " + Num(total) + L"\x01";
        if (it.type == "option" || it.type == "music")
            return s + it.title + L"\x01" + OptionInfo(it.id) + L"\x01";
        if (it.type == "channel")
            return s + it.title + L"\x01" + (it.subtitle.empty() ? std::wstring() : L"Channel " + it.subtitle + L"\x01") +
                   L"Live TV\x01";
        if (IsEpisode(it))
        {
            s += (it.grandparentTitle.empty() ? it.title : it.grandparentTitle) + L"\x01";
            if (it.parentIndex) s += L"Season " + Num(it.parentIndex) + L"\x01";
            if (it.index) s += L"Episode " + Num(it.index) + L"\x01";
            s += it.title + L"\x01";
        }
        else
        {
            s += it.title + L"\x01";
            if (it.year) s += Num(it.year) + L"\x01";
            if (it.type == "show" && it.childCount) s += Num(it.childCount) + (it.childCount == 1 ? L" Season" : L" Seasons") + L"\x01";
            if (it.type == "movie" && it.durationMs) s += Duration(it.durationMs) + L"\x01";
        }
        if (!it.contentRating.empty()) s += Wide(it.contentRating) + L"\x01";
        return s;
    }

    void Shell::DrawHome(DWORD now)
    {
        DrawBackdrop(std::string(), now);   // crossfades with the previous screen
        DrawTopRight(L"XenonFin", L"Home");
        if (!m_homeLoaded)
        {
            const wchar_t* msg = m_homeLoading ? L"Loading your library\x2026" : L"Can't reach the Jellyfin server";
            m_fonts.Draw(msg, 34, 120, 28, xf::Regular, kWhite);
            if (!m_homeLoading)
            {
                m_fonts.Draw(Wide(m_homeError).c_str(), 34, 160, 16, xf::Regular, kHeaderDim, 560);
                DrawLegend(true, false, false, L"Retry");
            }
            DrawSphere(now);
            return;
        }
        // Header stack: focused row at the bottom, the rows that follow above it.
        const float stack = Tween(m_stackFrom, m_stackTo, m_stackStart, now, 220);
        for (int i = 0; i < (int)m_rows.size(); ++i)
        {
            const float level = (i - stack) + 1;   // 1 = focused
            if (level < 0 || level > 4) continue;
            const int l0 = (int)floorf(level);
            const int l1 = l0 + 1 > 4 ? 4 : l0 + 1;
            const float t = level - l0;
            const float y = Lerp(kStackY[l0], kStackY[l1], t);
            const float size = Lerp(kStackSize[l0], kStackSize[l1], t);
            const DWORD c = Mix(kStackColor[l0], kStackColor[l1], t);
            if ((c >> 24) < 4) continue;
            m_fonts.Draw(m_rows[i].name.c_str(), 26, y - size, size, xf::Regular, c, 520);
        }
        // Posters: the old row fades out (120 ms), the new row fades in (150 ms).
        const DWORD since = now - m_rowChange;
        int showRow = m_row;
        float rowAlpha = 1;
        if (m_rowChange && since < 120) { showRow = m_prevRow; rowAlpha = 1 - since / 120.0f; }
        else if (m_rowChange && since < 270) rowAlpha = (since - 120) / 150.0f;
        Row& row = m_rows[showRow];
        const int count = (int)row.items.size();
        const float scroll = Tween(row.scrollFrom, row.scrollTo, row.scrollStart, now, 220);
        float bounce = 0;
        if (row.bounceDir && now - row.bounceStart < 240)
            bounce = row.bounceDir * 9 * sinf(3.14159f * (now - row.bounceStart) / 240.0f);
        const bool progress = row.kind == ROW_RESUME;
        // Draw far to near so nearer posters overlap.
        for (int i = count - 1; i >= 0; --i)
        {
            const float pos = (i - scroll) + 1;   // slot coordinate
            if (pos < 0 || pos > kSlots - 1) continue;
            const int s0 = (int)floorf(pos);
            const int s1 = s0 + 1 > kSlots - 1 ? kSlots - 1 : s0 + 1;
            const float t = pos - s0;
            const float w = Lerp(kSlotW[s0], kSlotW[s1], t);
            const float x = Lerp(kSlotX[s0], kSlotX[s1], t) + bounce;
            const float alpha = Lerp(kSlotAlpha[s0], kSlotAlpha[s1], t) * rowAlpha;
            const float bright = Lerp(kSlotBright[s0], kSlotBright[s1], t);
            if (row.kind == ROW_LIVETV)
            {
                // Channel cards: the Options tile shape and size, dark, logo in the middle.
                const float k = 1.3f, tw = w * k, th = w * 0.98f, bottom = kCarouselY + w * kPosterAspect * 0.5f;
                const float tx = kSlotX[1] + (x - kSlotX[1]) * k;
                DrawChannelCard(row.items[i], tx, bottom - th, tw, th, alpha, bright);
            }
            else if (row.kind == ROW_OPTIONS || row.kind == ROW_MUSIC)
            {
                // Dashboard-style tiles (landscape), standing on the poster baseline.
                // Wider than the posters (user request): the poster layout scaled
                // 1.3x from the focused slot's left edge, so the gaps grow too.
                const float k = 1.3f, tw = w * k, th = w * 0.98f, bottom = kCarouselY + w * kPosterAspect * 0.5f;
                const float tx = kSlotX[1] + (x - kSlotX[1]) * k;
                DrawOptionTile(row.items[i].id, row.items[i].title, OptionTileSub(row.items[i].id),
                               tx, bottom - th, tw, th, alpha, bright);
            }
            else
                DrawPoster(row.items[i], progress, x, kCarouselY, w, w * kPosterAspect, alpha, bright);
        }
        // Prefetch: the focused row ahead of the focus, then the neighbour rows.
        for (int k = 0; k < 10 && row.focus + k < count; ++k)
        {
            const Jellyfin::Item& p = row.items[row.focus + k];
            if (row.kind == ROW_LIVETV) m_images.Prefetch(p.thumb, 240, -136, 1 + k / 5);   // channel logos (fit)
            else m_images.Prefetch(PosterPath(p), kPosterW, kPosterH, 1 + k / 5);
        }
        for (int n = -1; n <= 1; n += 2)
        {
            const int r = m_row + n;
            if (r < 0 || r >= (int)m_rows.size()) continue;
            const Row& other = m_rows[r];
            for (int k = 0; k < 5 && other.focus + k < (int)other.items.size(); ++k)
            {
                const Jellyfin::Item& p = other.items[other.focus + k];
                if (other.kind == ROW_LIVETV) m_images.Prefetch(p.thumb, 240, -136, 3);
                else m_images.Prefetch(PosterPath(p), kPosterW, kPosterH, 3);
            }
        }
        // Info line under the carousel (title/season/rating live only here).
        const Row& cur = m_rows[m_row];
        const float iy = 392;
        if (!cur.items.empty() && rowAlpha > 0 && showRow == m_row)
        {
            const std::wstring info = InfoLine(cur.items[cur.focus], cur.focus,
                                               cur.total > (int)cur.items.size() ? cur.total : (int)cur.items.size());
            float x = 26;
            size_t start = 0;
            int part = 0;
            while (start < info.size() && x < 600)
            {
                size_t end = info.find(L'\x01', start);
                if (end == std::wstring::npos) end = info.size();
                const std::wstring seg = info.substr(start, end - start);
                if (part > 0)
                {
                    gfx::Rect(x + 6, iy + 4, 1, 14, Alpha(kFloorText2, rowAlpha));
                    x += 13;
                }
                const bool title = part == 1;
                x += m_fonts.Draw(seg.c_str(), x, iy, 17, title ? xf::Medium : xf::Regular,
                                  Alpha(title ? kFloorText : kFloorText2, rowAlpha), 600 - x);
                start = end + 1;
                ++part;
            }
        }
        else if (showRow != m_row) { }   // mid row change: nothing
        else if (cur.loading || !cur.loaded)
            m_fonts.Draw(L"Loading\x2026", 26, iy, 17, xf::Regular, kFloorText2);
        else if (cur.failed)
            m_fonts.Draw(L"Couldn't load this row", 26, iy, 17, xf::Regular, kFloorText2);
        else
            m_fonts.Draw(L"Nothing here yet", 26, iy, 17, xf::Regular, kFloorText2);
        const bool playable = !cur.items.empty() && cur.items[cur.focus].Playable();
        const bool channel = cur.kind == ROW_LIVETV && !cur.items.empty();
        const bool shuffle = cur.kind == ROW_MUSIC && !cur.items.empty() && cur.items[cur.focus].id == "shuffle";
        DrawLegend(!cur.items.empty(), false, playable, channel ? L"Watch" : shuffle ? L"Play" : L"Select",
                   playable && cur.items[cur.focus].viewOffsetMs > 0 ? L"Resume" : L"Play");
        DrawSphere(now);
    }

    void Shell::DrawFit(IDirect3DTexture9* tex, float x, float y, float w, float h, DWORD tint)
    {
        // Whole picture inside the box with its own proportions (never stretched).
        if (!tex) return;
        D3DSURFACE_DESC desc;
        tex->GetLevelDesc(0, &desc);   // d3d9.h:1041
        if (!desc.Width || !desc.Height) return;
        const float s = w / desc.Width < h / desc.Height ? w / desc.Width : h / desc.Height;
        const float dw = desc.Width * s, dh = desc.Height * s;
        gfx::RoundImage(tex, x + (w - dw) * 0.5f, y + (h - dh) * 0.5f, dw, dh, 2, tint, tint);
    }

    void Shell::DrawChannelCard(const Jellyfin::Item& it, float x, float y, float w, float h, float alpha, float bright)
    {
        if (alpha <= 0.01f || x > 720 || x + w < -80) return;
        const float r = PosterRadius(w) + 1;
        gfx::Blob(x + w * 0.5f, y + h + 2, w * 0.62f, 6, Alpha(0x60000000, alpha));   // contact shadow
        // Dark card so light and colourful logos both read well.
        gfx::RoundPanel(x, y, w, h, r, Alpha(Mix(0xFF2C343C, 0xFF000000, 1 - bright), alpha),
                        Alpha(Mix(0xFF0F1317, 0xFF000000, 1 - bright), alpha), Alpha(0xFF4A5660, alpha * bright), 1);
        gfx::VGradient(x + r, y + 1, w - 2 * r, h * 0.3f, Alpha(0x14FFFFFF, alpha), 0x00FFFFFF);
        const float lx = x + w * 0.1f, ly = y + h * 0.08f, lw = w * 0.8f, lh = h * 0.56f;
        // Logo (Jellyfin channel image, its own proportions, on this card's colour).
        IDirect3DTexture9* logo = m_images.Get(it.thumb, 240, -136, 0);
        if (logo) DrawFit(logo, lx, ly, lw, lh, Gray(bright, alpha));
        else
        {
            const std::wstring big = it.subtitle.empty() ? std::wstring(L"TV") : it.subtitle;
            const float size = h * 0.3f;
            const float bw = m_fonts.Width(big.c_str(), size, xf::Bold);
            m_fonts.Draw(big.c_str(), x + (w - bw) * 0.5f, ly + (lh - m_fonts.LineHeight(size, xf::Bold)) * 0.5f, size,
                         xf::Bold, Alpha(Mix(0xFF9AA4AC, 0xFF000000, 1 - bright), alpha));
        }
        // Number and name, bottom left (no guide data).
        const float ls = w * 0.095f;
        if (ls >= 10)
        {
            const float ty = y + h - ls - 9;
            float tx = x + w * 0.06f;
            if (!it.subtitle.empty())
                tx += m_fonts.Draw(it.subtitle.c_str(), tx, ty, ls, xf::Medium,
                                   Alpha(Mix(kGlossTop, 0xFF000000, 1 - bright), alpha)) + ls * 0.4f;
            m_fonts.Draw(it.title.c_str(), tx, ty, ls, xf::Regular, Alpha(Mix(kWhite, 0xFF000000, 1 - bright), alpha),
                         x + w * 0.95f - tx);
        }
        gfx::RoundRect(x, y + h + 1, w, h * 0.26f, r, Alpha(0x30303A44, alpha * bright), 0x00303A44);   // floor reflection
    }

    void Shell::DrawPanel(float x, float y, float w, float h, float alpha)
    {
        gfx::Blob(x + w * 0.5f, y + h * 0.5f, w * 0.62f, h * 0.6f, Alpha(0x50000000, alpha));
        gfx::RoundPanel(x, y, w, h, 5, Alpha(kPanelTop, alpha), Alpha(kPanelBottom, alpha),
                        Alpha(0xFF5D6E78, alpha), 1);
        gfx::VGradient(x + 1, y + 1, w - 2, 30, Alpha(0x18FFFFFF, alpha), 0x00FFFFFF);   // top sheen
    }

    void Shell::DrawSelection(float x, float y, float w, float h)
    {
        // NXE green gloss row: gradient, lighter top half, thin bright rim.
        gfx::RoundRect(x, y, w, h, 3, 0xFF6FB51E, 0xFF3F7F0C);
        gfx::RoundRect(x + 1, y + 1, w - 2, h - 2, 3, kGlossTop, kGlossBottom);
        gfx::RoundRect(x + 2, y + 1, w - 4, h * 0.48f, 3, 0x60FFFFFF, 0x18FFFFFF);
    }

    void Shell::DrawMarquee(const std::wstring& text, float x, float y, float size, xf::Weight w, DWORD color,
                            float width, DWORD since, DWORD now, DWORD shadow)
    {
        const float tw = m_fonts.Width(text.c_str(), size, w);
        if (tw <= width) { m_fonts.Draw(text.c_str(), x, y, size, w, color, 0, shadow); return; }
        // Selected row only: hold 2.5 s, scroll, pause 1 s, return, repeat (U5).
        const float dist = tw - width + 12;
        const DWORD scrollMs = (DWORD)(dist / 40.0f * 1000);
        const DWORD cycle = 2500 + scrollMs + 1000;
        const DWORD t = now - since;
        const DWORD n = t / cycle;
        if (m_marqueeRepeats > 0 && n >= (DWORD)m_marqueeRepeats)
        { m_fonts.Draw(text.c_str(), x, y, size, w, color, width, shadow); return; }
        const DWORD c = t % cycle;
        float off = 0;
        if (c > 2500) off = c < 2500 + scrollMs ? dist * (c - 2500) / (float)scrollMs : dist;
        gfx::Clip(x, y - 2, width, m_fonts.LineHeight(size, w) + 4);
        m_fonts.Draw(text.c_str(), x - off, y, size, w, color, 0, shadow);
    }

    void Shell::DrawBackdrop(const std::string& art, DWORD now)
    {
        // Backdrops never fade with the content: during a fade-in a new
        // backdrop crossfades over the previous screen's backdrop/background.
        const float content = gfx::GetAlpha();
        m_lastBackdrop = art.empty() ? std::string("-") : art;
        float a = 1;
        if (m_transIn && now - m_transIn < 150 && m_prevBackdrop != m_lastBackdrop)
        {
            a = (now - m_transIn) / 150.0f;
            const std::string prev = m_prevBackdrop;
            IDirect3DTexture9* old = prev.empty() || prev == "-" ? NULL : m_images.Get(prev, kBackW, kBackH, 0);
            gfx::SetAlpha(1);
            if (old)
            {
                UseFull();
                gfx::Rect(0, 0, 640, 480, 0xFF000000);
                gfx::Image(old, 0, 0, 640, 480, 0xFFA8ACB0, 0xFF646A70, 0.125f, 0, 0.875f, 1);
                UseSafe();
            }
            else DrawBackground();
        }
        IDirect3DTexture9* tex = art.empty() ? NULL : m_images.Get(art, kBackW, kBackH, 0);
        gfx::SetAlpha(a);
        if (!tex) DrawBackground();
        else
        {
            // 16:9 art cropped to the 4:3 screen (full screen), dimmed for legibility.
            UseFull();
            gfx::Rect(0, 0, 640, 480, 0xFF000000);
            gfx::Image(tex, 0, 0, 640, 480, 0xFFA8ACB0, 0xFF646A70, 0.125f, 0, 0.875f, 1);
            UseSafe();
        }
        gfx::SetAlpha(content);
        m_lastBackdrop = art.empty() ? std::string("-") : art;
    }

    void Shell::DrawList(DWORD now)
    {
        List& l = m_lists.back();
        DrawBackdrop(l.parent.art, now);
        m_fonts.Draw(l.title.c_str(), 34, 26, 30, xf::Regular, kWhite, 560, kShadow);
        const int count = (int)l.items.size();
        const bool episodes = l.parent.type == "season";
        const bool music = IsMusicList(l);
        // Right panel (behind), then the main list panel (NXE Game Library).
        const float rx = 330, ry = 96, rw = 270, rh = 284;
        DrawPanel(rx, ry, rw, rh, 1);
        const float lx = 40, ly = 70, lw = 300, lh = 330;
        DrawPanel(lx, ly, lw, lh, 1);
        m_fonts.Draw(l.header.c_str(), lx + 18, ly + 12, 20, xf::Medium, kWhite, lw - 36);
        const float rowsY = ly + 44, rowH = 44, viewH = 6 * rowH;
        if (!count)
        {
            m_fonts.Draw(l.loading ? L"Loading\x2026" : (l.failed ? L"Couldn't load this list" : L"Nothing here"),
                         lx + 18, rowsY + 8, 17, xf::Regular, kPanelText2);
        }
        const float view = Tween(l.viewFrom, l.viewTo, l.viewStart, now, 220);
        gfx::Clip(lx + 2, rowsY, lw - 4, viewH);
        for (int i = (int)floorf(view); i < count && i < view + 7; ++i)
        {
            if (i < 0) continue;
            const Jellyfin::Item& it = l.items[i];
            const float y = rowsY + (i - view) * rowH;
            const bool sel = i == l.focus;
            if (sel) DrawSelection(lx + 8, y + 1, lw - 16, rowH - 2);
            else gfx::Rect(lx + 14, y + rowH - 1, lw - 28, 1, 0x26FFFFFF);
            // Small artwork at the left of the row.
            float tx = lx + 16;
            if (episodes)
            {
                IDirect3DTexture9* t = m_images.Get(it.thumb, kStillW, kStillH, sel ? 0 : 2);
                if (t) gfx::RoundImage(t, tx, y + 5, 60, 34, 2); else gfx::Rect(tx, y + 5, 60, 34, 0x40000000);
                tx += 68;
            }
            else if (music)
            {
                // Square covers (artists: their picture), small.
                IDirect3DTexture9* t = m_images.Get(MusicArt(it), 120, 120, sel ? 0 : 2);
                if (t) gfx::RoundImage(t, tx, y + 4, 36, 36, 2); else gfx::Rect(tx, y + 4, 36, 36, 0x40000000);
                tx += 44;
            }
            else
            {
                IDirect3DTexture9* t = m_images.Get(PosterPath(it), kPosterW, kPosterH, sel ? 0 : 2);
                if (t) gfx::RoundImage(t, tx, y + 4, 24, 36, 1.5f); else gfx::Rect(tx, y + 4, 24, 36, 0x40000000);
                tx += 32;
            }
            std::wstring title = it.title;
            if ((episodes || it.type == "track") && it.index) title = Num(it.index) + L". " + it.title;
            std::wstring sub;
            if (music)
            {
                if (it.type == "track") sub = Clock(it.durationMs / 1000.0) + (it.grandparentTitle.empty() ? L"" : L" \x2022 " + it.grandparentTitle);
                else if (it.type == "album") sub = it.grandparentTitle + (it.year ? (it.grandparentTitle.empty() ? L"" : L" \x2022 ") + Num(it.year) : L"");
            }
            else if (episodes) sub = it.durationMs ? Duration(it.durationMs) : L"";
            else if (it.type == "season" || it.type == "show")
                sub = it.leafCount ? Num(it.leafCount) + (it.leafCount == 1 ? L" episode" : L" episodes") : L"";
            else if (it.year) sub = Num(it.year);
            if (music) { }
            else if (it.played) sub += sub.empty() ? L"Watched" : L" \x2022 Watched";
            else if (it.viewOffsetMs > 0 && it.durationMs > 0)
                sub += (sub.empty() ? L"" : L" \x2022 ") + Num(it.viewOffsetMs * 100 / it.durationMs) + L"% watched";
            const float textW = lx + lw - 16 - tx;
            if (sel)
            {
                DrawMarquee(title, tx, y + 4, 18, xf::Medium, kWhite, textW, m_focusSince, now, 0x60000000);
                gfx::Clip(lx + 2, rowsY, lw - 4, viewH);
            }
            else m_fonts.Draw(title.c_str(), tx, y + 4, 18, xf::Regular, kWhite, textW);
            m_fonts.Draw(sub.c_str(), tx, y + 24, 14, xf::Regular, sel ? 0xFFE8F5D8 : kPanelText3, textW);
        }
        gfx::NoClip();
        if (count > 6)
        {
            const int total = l.total > count ? l.total : count;
            const float th = viewH * 6 / total < 18 ? 18 : viewH * 6 / total;
            const float ty = rowsY + (viewH - th) * (view / (total - 6 > 0 ? total - 6 : 1));
            gfx::Rect(lx + lw - 7, rowsY, 2, viewH, 0x26FFFFFF);
            gfx::Rect(lx + lw - 8, ty, 4, th, 0xA0FFFFFF);
        }
        // Right panel: the focused item.
        if (count)
        {
            const Jellyfin::Item& it = l.items[l.focus];
            float y = ry + 14;
            if (episodes)
            {
                IDirect3DTexture9* t = m_images.Get(it.thumb, kStillW, kStillH, 0);
                if (t) gfx::RoundImage(t, rx + 14, y, 242, 136, 3); else gfx::Rect(rx + 14, y, 242, 136, 0x40000000);
                y += 144;
                m_fonts.Draw(it.title.c_str(), rx + 14, y, 18, xf::Medium, kWhite, 242);
                y += 24;
                std::wstring meta = L"S" + Num(it.parentIndex) + L"E" + Num(it.index);
                if (it.durationMs) meta += L" \x2022 " + Duration(it.durationMs);
                if (!it.contentRating.empty()) meta += L" \x2022 " + Wide(it.contentRating);
                m_fonts.Draw(meta.c_str(), rx + 14, y, 14, xf::Regular, kPanelText2, 242);
                y += 22;
            }
            else if (music)
            {
                // Cover with its own proportions, then title, artist, album / year.
                IDirect3DTexture9* t = m_images.Get(MusicArt(it), 300, -300, 0);
                if (t) DrawFit(t, rx + 14, y, 242, 150, 0xFFFFFFFF);
                else gfx::Rect(rx + 14 + 46, y, 150, 150, 0x40000000);
                y += 158;
                m_fonts.Draw(it.title.c_str(), rx + 14, y, 18, xf::Medium, kWhite, 242);
                y += 23;
                std::wstring meta = it.grandparentTitle;
                if (it.type == "track" && !it.parentTitle.empty()) meta += (meta.empty() ? L"" : L" \x2022 ") + it.parentTitle;
                if (it.type == "album" && it.year) meta += (meta.empty() ? L"" : L" \x2022 ") + Num(it.year);
                if (it.type == "track" && it.durationMs) meta += L" \x2022 " + Clock(it.durationMs / 1000.0);
                m_fonts.Draw(meta.c_str(), rx + 14, y, 14, xf::Regular, kPanelText2, 242);
                y += 22;
            }
            else
            {
                IDirect3DTexture9* t = m_images.Get(PosterPath(it), kPosterW, kPosterH, 0);
                if (t) gfx::RoundImage(t, rx + 14, y, 92, 138, 3); else gfx::Rect(rx + 14, y, 92, 138, 0x40000000);
                std::vector<std::wstring> tl;
                m_fonts.Wrap(it.title.c_str(), 18, xf::Medium, 150, tl, 3);
                float ty = y;
                for (size_t k = 0; k < tl.size(); ++k, ty += 22)
                    m_fonts.Draw(tl[k].c_str(), rx + 114, ty, 18, xf::Medium, kWhite, 150);
                std::wstring meta;
                if (it.year) meta = Num(it.year);
                if (it.leafCount) meta += (meta.empty() ? L"" : L" \x2022 ") + Num(it.leafCount) + L" episodes";
                m_fonts.Draw(meta.c_str(), rx + 114, ty + 4, 14, xf::Regular, kPanelText2, 150);
                y += 146;
            }
            std::vector<std::wstring> lines;
            const std::wstring summary = it.summary.empty() && !episodes ? l.parent.summary : it.summary;
            const int maxLines = (int)((ry + rh - 12 - y) / 18);
            m_fonts.Wrap(summary.c_str(), 14, xf::Regular, 242, lines, maxLines > 0 ? maxLines : 1);
            for (size_t k = 0; k < lines.size(); ++k, y += 18)
                m_fonts.Draw(lines[k].c_str(), rx + 14, y, 14, xf::Regular, 0xFFC8D0D6, 242);
            // Prefetch the next rows' artwork.
            for (int k = l.focus + 1; k < count && k < l.focus + 6; ++k)
            {
                if (music) m_images.Prefetch(MusicArt(l.items[k]), 120, 120, 2);
                else m_images.Prefetch(episodes ? l.items[k].thumb : PosterPath(l.items[k]),
                                       episodes ? kStillW : kPosterW, episodes ? kStillH : kPosterH, 2);
            }
        }
        const std::wstring counter = count ? Num(l.focus + 1) + L" of " + Num(l.total > count ? l.total : count) : L"";
        m_fonts.Draw(counter.c_str(), 44, 406, 16, xf::Regular, kWhite, 0, kShadow);
        const std::string ftype = count ? l.items[l.focus].type : std::string();
        const bool playable = count && (l.items[l.focus].Playable() || ftype == "track" || ftype == "album" ||
                                        ftype == "artist");
        const float lx2 = DrawLegend(count > 0, true, playable, ftype == "track" ? L"Play" : L"Select",
                                     playable && l.items[l.focus].Playable() && l.items[l.focus].viewOffsetMs > 0
                                         ? L"Resume" : L"Play");
        if (count > 6) DrawSymbolHint(lx2, L"\x5F\x60", L"Page");
        DrawSphere(now);
    }

    void Shell::DrawDetails(DWORD now)
    {
        Details& d = m_details;
        const Jellyfin::Item& it = d.item;
        DrawBackdrop(it.art, now);
        const bool resume = it.viewOffsetMs > 0;
        const std::wstring top = IsEpisode(it) && !it.grandparentTitle.empty() ? it.grandparentTitle : it.title;
        m_fonts.Draw(top.c_str(), 34, 26, 30, xf::Regular, kWhite, 560, kShadow);
        const float px = 40, py = 70, pw = 560, ph = 330;
        DrawPanel(px, py, pw, ph, 1);
        // 16:9 thumbnail: the episode still, or a movie's backdrop.
        const std::string thumbPath = IsEpisode(it) || it.art.empty() ? it.thumb : it.art;
        const bool still = IsEpisode(it) || !it.art.empty();
        IDirect3DTexture9* t = m_images.Get(thumbPath, still ? kStillW : kBackW, still ? kStillH : kBackH, 0);
        if (t) gfx::RoundImage(t, px + 16, py + 16, 240, 135, 3);
        else gfx::Rect(px + 16, py + 16, 240, 135, 0x40000000);
        // Title and facts.
        const float tx = px + 272, tw = pw - 288;
        float y = py + 14;
        std::vector<std::wstring> tl;
        m_fonts.Wrap(it.title.c_str(), 22, xf::Medium, tw, tl, 2);
        for (size_t k = 0; k < tl.size(); ++k, y += 26)
            m_fonts.Draw(tl[k].c_str(), tx, y, 22, xf::Medium, kWhite, tw);
        std::wstring facts;
        if (IsEpisode(it)) facts = L"S" + Num(it.parentIndex) + L"E" + Num(it.index);
        if (it.year) facts += (facts.empty() ? L"" : L" \x2022 ") + Num(it.year);
        if (!it.contentRating.empty()) facts += (facts.empty() ? L"" : L" \x2022 ") + Wide(it.contentRating);
        if (it.rating > 0) { wchar_t r[16]; swprintf_s(r, L"%.1f", it.rating); facts += (facts.empty() ? L"" : L" \x2022 ") + std::wstring(r) + L"/10"; }
        m_fonts.Draw(facts.c_str(), tx, y + 2, 15, xf::Regular, kPanelText2, tw);
        y += 22;
        if (it.durationMs > 0)
        {
            // "Ends at": console local clock (GetLocalTime) + time left.
            SYSTEMTIME st;
            GetLocalTime(&st);
            const int left = (it.durationMs - it.viewOffsetMs) / 1000;
            const int endMin = (st.wHour * 60 + st.wMinute) + (left + 59) / 60;
            wchar_t b[64];
            swprintf_s(b, L"%s \x2022 Ends at %02d:%02d", Duration(it.durationMs).c_str(), (endMin / 60) % 24, endMin % 60);
            m_fonts.Draw(b, tx, y + 2, 15, xf::Regular, kPanelText2, tw);
            y += 22;
        }
        // Buttons.
        std::vector<std::wstring> labels;
        if (resume) labels.push_back(L"Resume from " + Clock(it.viewOffsetMs / 1000.0));
        labels.push_back(resume ? L"Play from the beginning" : L"Play");
        labels.push_back(it.played ? L"Mark as unwatched" : L"Mark as watched");
        float by = py + 166 - 30 * labels.size();
        if (by < y + 6) by = y + 6;
        for (size_t k = 0; k < labels.size(); ++k, by += 30)
        {
            const bool sel = (int)k == d.button && d.scroll == 0;
            if (sel) DrawSelection(tx - 4, by, tw + 4, 27);
            else gfx::Rect(tx, by + 26, tw - 4, 1, 0x26FFFFFF);
            m_fonts.Draw(labels[k].c_str(), tx + 6, by + 4, 16, sel ? xf::Medium : xf::Regular, kWhite, tw - 12);
        }
        // Description (scrolls with Down after the last button).
        const float oy = py + 162, oh = 90;
        gfx::Clip(px + 16, oy, pw - 32, oh);
        if (d.loading && d.overview.empty())
            m_fonts.Draw(L"Loading\x2026", px + 16, oy + 2, 15, xf::Regular, kPanelText2);
        for (int k = d.scroll; k < (int)d.overview.size() && k < d.scroll + 5; ++k)
            m_fonts.Draw(d.overview[k].c_str(), px + 16, oy + 2 + (k - d.scroll) * 18, 15, xf::Regular,
                         0xFFD8DEE2, pw - 40);
        gfx::NoClip();
        if ((int)d.overview.size() > 5)
        {
            const float th = oh * 5 / d.overview.size();
            const float ty = oy + (oh - th) * d.scroll / (float)(d.overview.size() - 5);
            gfx::Rect(px + pw - 12, oy, 2, oh, 0x26FFFFFF);
            gfx::Rect(px + pw - 13, ty, 4, th, 0xA0FFFFFF);
        }
        // Tracks and video facts (MediaStreams).
        float fy = py + 262;
        gfx::Rect(px + 16, fy - 6, pw - 32, 1, 0x26FFFFFF);
        // Audio and subtitles are choosable rows (A7): Left/Right or A change them.
        struct F { const wchar_t* label; std::wstring value; int row; };
        const int nb = resume ? 3 : 2;
        const int rowAudio = d.audio.size() > 1 ? nb : -1;
        const int rowSubs = d.subs.empty() ? -1 : nb + (rowAudio >= 0 ? 1 : 0);
        F f[3] = { { L"Audio", TrackValue(true), rowAudio }, { L"Subtitles", TrackValue(false), rowSubs },
                   { L"Video", d.video.empty() ? std::wstring(d.loaded ? L"None" : L"\x2026") : d.video, -1 } };
        for (int k = 0; k < 3; ++k, fy += 20)
        {
            const bool sel = f[k].row >= 0 && f[k].row == d.button && d.scroll == 0;
            if (sel)
            {
                DrawSelection(px + 10, fy - 3, pw - 20, 20);
                TriangleLeft(px + pw - 46, fy + 2, 10, 0xE0FFFFFF);
                Triangle(px + pw - 30, fy + 2, 10, 0xE0FFFFFF);
            }
            m_fonts.Draw(f[k].label, px + 16, fy, 14, xf::Medium, sel ? kWhite : kPanelText3);
            m_fonts.Draw(f[k].value.c_str(), px + 100, fy, 14, sel ? xf::Medium : xf::Regular, kWhite,
                         pw - (sel ? 156 : 116));
        }
        DrawLegend(true, true, true, L"Select", resume ? L"Resume" : L"Play");
        DrawSphere(now);
    }

    void Shell::Render(DWORD now)
    {
        if (!m_fonts.Ready()) return;
        UseSafe();
        gfx::SetAlpha(TransitionAlpha(now));
        if (m_screen == HOME) DrawHome(now);
        else if (m_screen == LIST && !m_lists.empty()) DrawList(now);
        else if (m_screen == DETAILS) DrawDetails(now);
        else if (m_screen == OPTIONS) DrawOptions(now);
        else if (m_screen == ABOUT) DrawAbout(now);
        else if (m_screen == CALIBRATE) DrawCalibrate(now);
        else if (m_screen == SIGNED_OUT) DrawSignedOut(now);
        else if (m_screen == LOGIN) DrawLogin(now);
        else { m_screen = HOME; DrawHome(now); }
        gfx::SetAlpha(1);
        gfx::NoClip();
        if (m_confirm) DrawConfirm();
        gfx::NoClip();
    }

    // --------------------------------------------------------------- options

    void Shell::OpenOptions(const std::string& which)
    {
        if (which == "signout")
        {
            m_confirm = true;
            m_confirmFocus = 1;   // Cancel first, like the dashboard
            Log::Write("OPTIONS sign out?");
            return;
        }
        if (which == "about")
        {
            m_screen = ABOUT;
            if (m_api && m_serverInfo.empty())
            {
                std::wstring* info = new std::wstring;
                Jellyfin::Client* api = m_api;
                m_tasks.Post(
                    [api, info]()
                    {
                        std::wstring name, version;
                        std::string err;
                        if (api->Ping(3000, name, version, err)) *info = name + L" \x2022 Jellyfin " + version;
                        else *info = L"Not reachable";
                    },
                    [this, info]()
                    {
                        m_serverInfo = *info;
                        Log::Write("ABOUT server '%s'", Ascii(m_serverInfo).c_str());
                        delete info;
                    });
            }
            Log::Write("OPTIONS about");
            return;
        }
        m_optPage = which;
        m_optFocus = 0;
        m_screen = OPTIONS;
        m_focusSince = GetTickCount();
        Log::Write("OPTIONS page=%s", which.c_str());
    }

    int Shell::OptionCount() const { return m_optPage == "video" ? 4 : 2; }

    std::wstring Shell::OptionName(int r) const
    {
        if (m_optPage == "library") return r == 0 ? L"Live TV" : L"Music";
        static const wchar_t* const video[4] = { L"Streaming quality", L"Widescreen video", L"Screen edges",
                                                 L"Playback info" };
        static const wchar_t* const audio[2] = { L"Subtitles", L"Sound" };
        return m_optPage == "video" ? video[r & 3] : audio[r & 1];
    }

    std::wstring Shell::OptionValue(int r) const
    {
        if (m_optPage == "library")
        {
            const bool available = r == 0 ? m_liveTvAvailable : m_musicAvailable;
            if (!available) return r == 0 ? L"No Live TV on this server" : L"No music library on this server";
            return (r == 0 ? m_settings.liveTv : m_settings.music) ? L"On" : L"Off";
        }
        if (m_optPage == "video")
        {
            // Same order as the app's presets (kPresetKbps / kPresetHeight).
            static const wchar_t* const q[4] = { L"Low \x2022 1.5 Mbps", L"Medium \x2022 3 Mbps",
                                                 L"High \x2022 6 Mbps", L"720p \x2022 4 Mbps" };
            static const wchar_t* const d[3] = { L"Letterbox", L"Stretch", L"Zoom" };
            if (r == 0) return q[m_settings.quality & 3];
            if (r == 1) return d[m_settings.display % 3];
            if (r == 2)
            {
                wchar_t b[64];
                swprintf_s(b, L"L%d T%d R%d B%d", m_settings.safe[0], m_settings.safe[1], m_settings.safe[2],
                           m_settings.safe[3]);
                return b;
            }
            return m_settings.stats ? L"On" : L"Off";
        }
        if (r == 0) return m_settings.subtitles ? L"Server default" : L"Off";
        return L"Stereo (AAC)";
    }

    std::wstring Shell::OptionHelp(int r) const
    {
        if (m_optPage == "library")
        {
            if (r == 0)
                return m_liveTvAvailable
                    ? L"Adds a Live TV row to the home screen: every channel with its logo, name and number. "
                      L"Pick one to watch it live."
                    : L"This Jellyfin server has no Live TV tuners or channels, so this can't be turned on.";
            return m_musicAvailable
                ? L"Adds a Music row to the home screen: browse albums and artists, or shuffle all your music."
                : L"This Jellyfin server has no music library, so this can't be turned on.";
        }
        if (m_optPage == "video")
        {
            if (r == 0) return L"How much picture detail the server sends. Lower settings start faster and "
                               L"stutter less on a slow network. Takes effect on the next video.";
            if (r == 1) return L"How 16:9 video fills this 4:3 screen. Y changes it while a video plays.";
            if (r == 2) return L"Fit the menus to your TV. Move each edge until it sits at the edge of the "
                               L"picture; backgrounds still fill the whole screen.";
            return L"Show the stream statistics line over the video. X shows or hides it while a video plays.";
        }
        if (r == 0) return L"Off never shows subtitles. Server default uses the subtitle track Jellyfin "
                           L"picks for you (some subtitles are drawn into the picture by the server).";
        return L"The server converts every soundtrack to stereo AAC for the console.";
    }

    void Shell::ChangeOption(int r, int dir)
    {
        Settings& s = m_settings;
        if (m_optPage == "library")
        {
            if (!(r == 0 ? m_liveTvAvailable : m_musicAvailable)) return;   // greyed out
            int& v = r == 0 ? s.liveTv : s.music;
            v = !v;
            Log::Write("OPTION library.%s = %d", r == 0 ? "live_tv" : "music", v);
            if (m_host) m_host->ApplySettings(s);
            // The home rows change now; Options stays focused (it is the last row).
            if (m_homeLoaded)
            {
                BuildRows(m_rows);
                m_row = m_prevRow = (int)m_rows.size() - 1;
                m_stackFrom = m_stackTo = (float)m_row;
            }
            return;
        }
        if (m_optPage == "video")
        {
            if (r == 0) s.quality = (s.quality + 4 + dir) % 4;
            else if (r == 1) s.display = (s.display + 3 + dir) % 3;
            else if (r == 3) s.stats = !s.stats;
            else return;
        }
        else if (r == 0) s.subtitles = !s.subtitles;
        else return;
        Log::Write("OPTION %s.%d = %s", m_optPage.c_str(), r, Ascii(OptionValue(r)).c_str());
        if (m_host) m_host->ApplySettings(s);
    }

    void Shell::OptionsInput(WORD pressed, WORD rep, DWORD now)
    {
        const WORD keys = pressed | rep;
        const int n = OptionCount();
        if (pressed & XINPUT_GAMEPAD_B) { Transition([this]() { m_screen = HOME; }, now); return; }
        if ((keys & XINPUT_GAMEPAD_DPAD_DOWN) && m_optFocus < n - 1) { ++m_optFocus; m_focusSince = now; }
        if ((keys & XINPUT_GAMEPAD_DPAD_UP) && m_optFocus > 0) { --m_optFocus; m_focusSince = now; }
        if (keys & XINPUT_GAMEPAD_DPAD_RIGHT) ChangeOption(m_optFocus, 1);
        if (keys & XINPUT_GAMEPAD_DPAD_LEFT) ChangeOption(m_optFocus, -1);
        if (pressed & XINPUT_GAMEPAD_A)
        {
            if (m_optPage == "video" && m_optFocus == 2)
            {
                // Screen edges: the Phase 1.2 calibration state machine
                // (XenonFin/src/ui/calibration_state.cpp), NXE drawing.
                ui::CalibrationState* c = (ui::CalibrationState*)m_calib;
                if (!c) m_calib = c = new ui::CalibrationState;
                ui::SafeInsets in;
                in.left = m_settings.safe[0]; in.top = m_settings.safe[1];
                in.right = m_settings.safe[2]; in.bottom = m_settings.safe[3];
                ui::CalibrationBegin(*c, in, 640, 480);
                c->previousButtons = XINPUT_GAMEPAD_A;
                m_screen = CALIBRATE;
                Log::Write("EDGES open L%d T%d R%d B%d", in.left, in.top, in.right, in.bottom);
            }
            else ChangeOption(m_optFocus, 1);
        }
    }

    void Shell::AboutInput(WORD pressed)
    {
        if (pressed & XINPUT_GAMEPAD_B) Transition([this]() { m_screen = HOME; }, GetTickCount());
    }

    // XNotifyQueueUI is not in the XDK headers: xam.xex export ordinal 656
    // (GetProcAddress by ordinal, winbase.h:805,2198), signature and the
    // arguments (type 14, user 0, areas 2) from XeUnshackle Utils.cpp and
    // Xenia xam_ui.cc (docs/THIRD_PARTY.md). Confirmed on the console (U8).
    bool Shell::QueueNotification(const std::wstring& message)
    {
        typedef VOID (*QueueUiFn)(int type, DWORD userIndex, ULONGLONG areas, PWCHAR text, PVOID context);
        static wchar_t text[128];
        wcsncpy_s(text, message.c_str(), _TRUNCATE);
        HMODULE xam = GetModuleHandle("xam.xex");
        QueueUiFn fn = xam ? (QueueUiFn)GetProcAddress(xam, (LPCSTR)656) : NULL;
        if (!fn) return false;
        fn(14, 0, 2, text, NULL);
        return true;
    }

    // Dashboard messages: tell the server this session takes DisplayMessage
    // (POST /Sessions/Capabilities, SessionController.cs:351, 204 expected),
    // then keep the websocket open (server_socket.h). supportsMediaControl
    // must be true: the dashboard shows "Send message" only when the session
    // has SupportsRemoteControl, which the server sets from
    // Capabilities.SupportsMediaControl plus an open websocket (SessionInfo.cs
    // SupportsRemoteControl; jellyfin-web DeviceCard.tsx canControl). Play /
    // playstate commands from other clients are logged and ignored.
    void Shell::StartRemoteMessages()
    {
        if (!m_api) return;
        Jellyfin::Client* api = m_api;
        int* status = new int(0);
        m_tasks.Post(
            [api, status]()
            {
                *status = Http::Request("POST", api->Base() + "/Sessions/Capabilities?supportedCommands=DisplayMessage"
                                        "&supportsMediaControl=true", api->Headers(), std::string(), 5000).status;
            },
            [this, api, status]()
            {
                Log::Write("WS capabilities -> HTTP %d", *status);
                delete status;
                if (api == m_api)
                {
                    m_socket.Start(api->Base(), api->Headers());
                    m_wsCheckTick = GetTickCount() + 4000;   // read our session back once (log only)
                }
            });
    }

    void Shell::CalibrateInput(WORD pressed, WORD held, DWORD now)
    {
        ui::CalibrationState& c = *(ui::CalibrationState*)m_calib;
        if (pressed & XINPUT_GAMEPAD_B)
        {
            Log::Write("EDGES cancel");
            m_screen = OPTIONS;
            return;
        }
        if (pressed & XINPUT_GAMEPAD_A)
        {
            m_settings.safe[0] = c.insets.left; m_settings.safe[1] = c.insets.top;
            m_settings.safe[2] = c.insets.right; m_settings.safe[3] = c.insets.bottom;
            UpdateSafe();
            Log::Write("EDGES saved L%d T%d R%d B%d", c.insets.left, c.insets.top, c.insets.right, c.insets.bottom);
            if (m_host) m_host->ApplySettings(m_settings);
            m_screen = OPTIONS;
            return;
        }
        if (pressed & XINPUT_GAMEPAD_Y)
        {
            // Reset = the whole picture (the NXE layout keeps its own margins).
            c.insets.left = c.insets.top = c.insets.right = c.insets.bottom = 0;
            c.repeatButtons = 0;
        }
        if (pressed & XINPUT_GAMEPAD_X) ui::CalibrationToggleMode(c);
        ui::CalibrationUpdate(c, held | pressed, now, 640, 480);
    }

    void Shell::ConfirmInput(WORD pressed, WORD rep)
    {
        const WORD keys = pressed | rep;
        if (pressed & XINPUT_GAMEPAD_B) { m_confirm = false; return; }
        if (keys & XINPUT_GAMEPAD_DPAD_UP) m_confirmFocus = 0;
        if (keys & XINPUT_GAMEPAD_DPAD_DOWN) m_confirmFocus = 1;
        if (!(pressed & XINPUT_GAMEPAD_A)) return;
        m_confirm = false;
        if (m_confirmFocus != 0 || !m_api) return;
        // Sign out: end this session's token on the server (Jellyfin
        // SessionController "Sessions/Logout"); the account in jellyfin.ini is
        // kept so A signs in again (keyboard sign-in is U9).
        m_signingOut = true;
        m_socket.Stop();
        m_screen = SIGNED_OUT;
        if (m_host) m_host->ForgetSignIn();   // the token ends with this session
        m_rows.clear();
        m_lists.clear();
        m_homeLoaded = false;
        m_images.DropQueued();
        int* status = new int(0);
        Jellyfin::Client* api = m_api;
        m_tasks.Post(
            [api, status]()
            {
                Http::Response r = Http::Request("POST", api->Base() + "/Sessions/Logout", api->Headers(),
                                                 std::string(), 5000);
                *status = r.status;
            },
            [this, status]()
            {
                m_signingOut = false;
                Log::Write("SIGN OUT /Sessions/Logout -> HTTP %d", *status);
                delete status;
            });
    }

    void Shell::SessionExpired(const std::string& message)
    {
        if (!m_host || m_screen == LOGIN) return;
        m_socket.Stop();
        m_host->ForgetSignIn();
        m_rows.clear();
        m_lists.clear();
        m_homeLoaded = false;
        m_images.DropQueued();
        m_homeError.clear();
        StartLogin(m_host, m_host->ServerUrl(), message);
    }

    void Shell::SignedOutInput(WORD pressed)
    {
        if (m_signingOut || !m_host) return;
        if (pressed & XINPUT_GAMEPAD_X) { m_homeError.clear(); StartLogin(m_host, m_host->ServerUrl(), ""); return; }
        if (!(pressed & XINPUT_GAMEPAD_A)) return;
        if (!m_host->HasSavedPassword()) { StartLogin(m_host, m_host->ServerUrl(), ""); return; }
        m_homeError.clear();
        Jellyfin::Client* api = m_host->SignIn();
        Log::Write("SIGN IN %s", api ? "ok" : "failed");
        if (api) Connect(api, m_host);
        else m_homeError = "Couldn't sign in. Check the server and try again.";
    }

    void Shell::DrawOptionIcon(const std::string& id, float cx, float cy, float s, float alpha, float bright)
    {
        // Own glossy icons in the spirit of the NXE system tiles: white at the
        // top shading to lime, with the tile green showing through the holes.
        const DWORD wt = Alpha(Mix(0xFFFFFFFF, 0xFF000000, 1 - bright), alpha);
        const DWORD wb = Alpha(Mix(0xFFD2EC82, 0xFF000000, 1 - bright), alpha);
        const DWORD ht = Alpha(Mix(0xFF4A8A12, 0xFF000000, 1 - bright), alpha);
        const DWORD hb = Alpha(Mix(0xFF74B82C, 0xFF000000, 1 - bright), alpha);
        if (id == "video")
        {
            // A television with a play symbol.
            const float w = s * 1.12f, h = s * 0.76f;
            gfx::RoundRect(cx - w / 2, cy - h / 2, w, h, s * 0.1f, wt, wb);
            gfx::RoundRect(cx - w / 2 + s * 0.08f, cy - h / 2 + s * 0.08f, w - s * 0.16f, h - s * 0.16f, s * 0.05f, ht, hb);
            Triangle(cx - s * 0.1f, cy - s * 0.17f, s * 0.34f, wt);
            gfx::VGradient(cx - s * 0.06f, cy + h / 2, s * 0.12f, s * 0.1f, wb, wb);
            gfx::RoundRect(cx - s * 0.32f, cy + h / 2 + s * 0.09f, s * 0.64f, s * 0.09f, s * 0.045f, wt, wb);
        }
        else if (id == "audio")
        {
            // A speaker sending out two sound waves.
            const float bx = cx - s * 0.52f;
            gfx::RoundRect(bx, cy - s * 0.17f, s * 0.22f, s * 0.34f, s * 0.04f, wt, wb);
            const int n = 14;
            for (int i = 0; i < n; ++i)
            {
                const float t = (i + 0.5f) / n, hh = s * (0.34f + 0.5f * t);
                gfx::VGradient(bx + s * 0.2f + i * s * 0.28f / n, cy - hh / 2, s * 0.28f / n + 0.4f, hh, wt, wb);
            }
            gfx::Clip(cx + s * 0.05f, cy - s * 0.7f, s * 0.7f, s * 1.4f);
            for (int k = 0; k < 2; ++k)
                for (int j = 0; j < 6; ++j)
                {
                    const float rr = s * (0.26f + k * 0.2f) + j * 0.7f;
                    gfx::Ring(cx - s * 0.04f, cy, rr, rr, wt);
                }
            gfx::NoClip();
        }
        else if (id == "about")
        {
            // An "i" in a ring.
            gfx::RoundRect(cx - s * 0.46f, cy - s * 0.46f, s * 0.92f, s * 0.92f, s * 0.46f, wt, wb);
            gfx::RoundRect(cx - s * 0.35f, cy - s * 0.35f, s * 0.7f, s * 0.7f, s * 0.35f, ht, hb);
            gfx::RoundRect(cx - s * 0.07f, cy - s * 0.26f, s * 0.14f, s * 0.14f, s * 0.07f, wt, wt);
            gfx::RoundRect(cx - s * 0.06f, cy - s * 0.07f, s * 0.12f, s * 0.33f, s * 0.03f, wt, wb);
        }
        else if (id == "library")
        {
            // Books on a shelf, the last one leaning.
            const float bw = s * 0.2f;
            gfx::RoundRect(cx - s * 0.5f, cy - s * 0.42f, bw, s * 0.8f, s * 0.03f, wt, wb);
            gfx::RoundRect(cx - s * 0.26f, cy - s * 0.3f, bw, s * 0.68f, s * 0.03f, wt, wb);
            gfx::Rect(cx - s * 0.45f, cy - s * 0.3f, bw * 0.5f, s * 0.05f, ht);
            gfx::Rect(cx - s * 0.21f, cy - s * 0.2f, bw * 0.5f, s * 0.05f, ht);
            for (int k = 0; k < 8; ++k)   // a leaning book, from offset slices
                gfx::Rect(cx + s * (0.0f + k * 0.035f), cy - s * 0.36f + k * s * 0.09f, bw, s * 0.09f + 0.5f, wt);
            gfx::RoundRect(cx - s * 0.56f, cy + s * 0.38f, s * 1.12f, s * 0.08f, s * 0.03f, wt, wb);
        }
        else if (id == "albums")
        {
            // A disc with its hole.
            gfx::RoundRect(cx - s * 0.46f, cy - s * 0.46f, s * 0.92f, s * 0.92f, s * 0.46f, wt, wb);
            gfx::Ring(cx, cy, s * 0.3f, s * 0.3f, ht);
            gfx::RoundRect(cx - s * 0.14f, cy - s * 0.14f, s * 0.28f, s * 0.28f, s * 0.14f, ht, hb);
            gfx::RoundRect(cx - s * 0.05f, cy - s * 0.05f, s * 0.1f, s * 0.1f, s * 0.05f, wt, wt);
        }
        else if (id == "artists")
        {
            // A singer (head and shoulders) and a music note.
            gfx::RoundRect(cx - s * 0.42f, cy - s * 0.44f, s * 0.34f, s * 0.34f, s * 0.17f, wt, wb);
            gfx::RoundRect(cx - s * 0.6f, cy - s * 0.04f, s * 0.7f, s * 0.5f, s * 0.22f, wt, wb);
            gfx::Rect(cx + s * 0.38f, cy - s * 0.46f, s * 0.07f, s * 0.6f, wt);
            gfx::RoundRect(cx + s * 0.16f, cy + s * 0.06f, s * 0.29f, s * 0.2f, s * 0.1f, wt, wb);
            gfx::Rect(cx + s * 0.38f, cy - s * 0.46f, s * 0.2f, s * 0.08f, wt);
        }
        else if (id == "shuffle")
        {
            // Two crossing arrows (stepped diagonals, no rotation in gfx).
            const int n = 9;
            for (int k = 0; k < n; ++k)
            {
                const float t = k / (float)(n - 1);
                gfx::Rect(cx - s * 0.5f + t * s * 0.78f, cy - s * 0.3f + t * s * 0.5f, s * 0.12f, s * 0.1f, wt);
                gfx::Rect(cx - s * 0.5f + t * s * 0.78f, cy + s * 0.2f - t * s * 0.5f, s * 0.12f, s * 0.1f, wt);
            }
            Triangle(cx + s * 0.32f, cy - s * 0.42f, s * 0.34f, wt);
            Triangle(cx + s * 0.32f, cy + s * 0.08f, s * 0.34f, wt);
        }
        else
        {
            // A person stepping out (arrow to the right).
            gfx::RoundRect(cx - s * 0.37f, cy - s * 0.46f, s * 0.3f, s * 0.3f, s * 0.15f, wt, wb);
            gfx::RoundRect(cx - s * 0.52f, cy - s * 0.11f, s * 0.6f, s * 0.54f, s * 0.2f, wt, wb);
            gfx::RoundRect(cx + s * 0.1f, cy + s * 0.04f, s * 0.22f, s * 0.12f, s * 0.03f, wt, wb);
            Triangle(cx + s * 0.3f, cy - s * 0.06f, s * 0.32f, wt);
        }
    }

    void Shell::DrawOptionTile(const std::string& id, const std::wstring& title, const std::wstring& sub,
                               float x, float y, float w, float h, float alpha, float bright, bool reflect)
    {
        if (alpha <= 0.01f || x > 720 || x + w < -80) return;
        const float r = PosterRadius(w) + 1;
        gfx::Blob(x + w * 0.5f, y + h + 2, w * 0.62f, 6, Alpha(0x60000000, alpha));   // contact shadow
        // Lime tile with a light top and faint bokeh rings (NXE system tiles).
        gfx::RoundRect(x, y, w, h, r, Alpha(Mix(0xFFB2DE48, 0xFF000000, 1 - bright), alpha),
                       Alpha(Mix(0xFF4E9214, 0xFF000000, 1 - bright), alpha));
        gfx::Blob(x + w * 0.45f, y + h * 0.14f, w * 0.5f, h * 0.4f, Alpha(0x48FFFFFF, alpha * bright));
        gfx::Blob(x + w * 0.86f, y + h * 0.24f, w * 0.22f, h * 0.3f, Alpha(0x30F4FF70, alpha * bright));
        static const float bk[6][3] = { { 0.12f, 0.30f, 0.06f }, { 0.84f, 0.20f, 0.07f }, { 0.90f, 0.58f, 0.05f },
                                        { 0.17f, 0.62f, 0.045f }, { 0.74f, 0.80f, 0.06f }, { 0.31f, 0.16f, 0.035f } };
        for (int k = 0; k < 6; ++k)
        {
            const float bx = x + w * bk[k][0], by = y + h * bk[k][1], br = w * bk[k][2];
            gfx::Ring(bx, by, br, br, Alpha(0x3CFFFFFF, alpha * bright));
            gfx::Blob(bx, by, br * 0.5f, br * 0.5f, Alpha(0x1CFFFFFF, alpha * bright));
        }
        gfx::RoundRect(x, y + h * 0.6f, w, h * 0.4f, r, 0x00000000, Alpha(0x30000000, alpha));
        // Icon with a soft floor glint under it.
        const float s = h * 0.46f, icx = x + w * 0.5f, icy = y + h * 0.4f;
        gfx::Blob(icx, icy + s * 0.66f, s * 0.5f, s * 0.1f, Alpha(0x38FFFFFF, alpha * bright));
        DrawOptionIcon(id, icx, icy, s, alpha, bright);
        // Labels bottom-left (title, smaller line under it).
        const float ls = w * 0.105f;
        const DWORD shadow = Alpha(0x50000000, alpha);
        if (ls >= 11 && !title.empty())
        {
            const float sub2 = ls * 0.8f < 14 ? 14 : ls * 0.8f;
            const bool two = !sub.empty() && w >= 140;
            m_fonts.Draw(title.c_str(), x + w * 0.06f, y + h - (two ? ls + sub2 + 6 : ls + 8), ls, xf::Regular,
                         Alpha(Mix(kWhite, 0xFF000000, 1 - bright), alpha), w * 0.9f, shadow);
            if (two)
                m_fonts.Draw(sub.c_str(), x + w * 0.06f, y + h - sub2 - 6, sub2, xf::Regular,
                             Alpha(Mix(0xFFE8F4D4, 0xFF000000, 1 - bright), alpha), w * 0.88f, shadow);
        }
        // Floor reflection (carousel only; tiles inside panels have none).
        if (reflect) gfx::RoundRect(x, y + h + 1, w, h * 0.26f, r, Alpha(0x305A9C16, alpha * bright), 0x005A9C16);
    }

    void Shell::DrawOptions(DWORD now)
    {
        DrawBackdrop(std::string(), now);   // crossfades with the previous screen
        DrawTopRight(L"XenonFin", L"Options");
        const bool video = m_optPage == "video", library = m_optPage == "library";
        const wchar_t* pageTitle = video ? L"Video" : library ? L"Library Options" : L"Audio";
        m_fonts.Draw(pageTitle, 34, 26, 30, xf::Regular, kWhite, 400, kShadow);
        const float rx = 330, ry = 96, rw = 270, rh = 284;
        DrawPanel(rx, ry, rw, rh, 1);
        const float lx = 40, ly = 70, lw = 300, lh = 330;
        DrawPanel(lx, ly, lw, lh, 1);
        m_fonts.Draw(L"Settings", lx + 18, ly + 12, 20, xf::Medium, kWhite, lw - 36);
        const float rowsY = ly + 44, rowH = 44;
        const int n = OptionCount();
        for (int i = 0; i < n; ++i)
        {
            const float y = rowsY + i * rowH;
            const bool sel = i == m_optFocus;
            // Read-only rows: Audio > Sound; Library Options the server can't offer (greyed out).
            const bool grey = library && !(i == 0 ? m_liveTvAvailable : m_musicAvailable);
            const bool fixed = (!video && !library && i == 1) || grey;
            if (sel && !grey) DrawSelection(lx + 8, y + 1, lw - 16, rowH - 2);
            else if (sel) gfx::RoundRect(lx + 8, y + 1, lw - 16, rowH - 2, 3, 0x40FFFFFF, 0x20FFFFFF);
            else gfx::Rect(lx + 14, y + rowH - 1, lw - 28, 1, 0x26FFFFFF);
            m_fonts.Draw(OptionName(i).c_str(), lx + 18, y + 4, 18, sel && !grey ? xf::Medium : xf::Regular,
                         grey ? kPanelText3 : kWhite, lw - 70);
            m_fonts.Draw(OptionValue(i).c_str(), lx + 18, y + 24, 14, xf::Regular,
                         grey ? 0xFF5C666F : sel ? 0xFFE8F5D8 : kPanelText2, lw - 70);
            if (sel && !fixed && !(video && i == 2))
            {
                TriangleLeft(lx + lw - 50, y + 15, 12, 0xE0FFFFFF);
                Triangle(lx + lw - 32, y + 15, 12, 0xE0FFFFFF);
            }
        }
        // Right panel: the tile, then the focused setting explained.
        DrawOptionTile(m_optPage, pageTitle, L"", rx + 14, ry + 14, 242, 112, 1, 1, false);
        const bool focusGrey = library && !(m_optFocus == 0 ? m_liveTvAvailable : m_musicAvailable);
        float y = ry + 136;
        m_fonts.Draw(OptionName(m_optFocus).c_str(), rx + 14, y, 18, xf::Medium, focusGrey ? kPanelText3 : kWhite, 242);
        y += 23;
        m_fonts.Draw(OptionValue(m_optFocus).c_str(), rx + 14, y, 15, xf::Regular, focusGrey ? kPanelText3 : kGlossTop, 242);
        y += 24;
        std::vector<std::wstring> lines;
        m_fonts.Wrap(OptionHelp(m_optFocus).c_str(), 14, xf::Regular, 242, lines, (int)((ry + rh - 10 - y) / 18));
        for (size_t k = 0; k < lines.size(); ++k, y += 18)
            m_fonts.Draw(lines[k].c_str(), rx + 14, y, 14, xf::Regular, 0xFFC8D0D6, 242);
        const bool fixed = (!video && !library && m_optFocus == 1) || focusGrey;
        DrawLegend(!fixed, true, false, video && m_optFocus == 2 ? L"Adjust" : L"Change");
        DrawSphere(now);
    }

    void Shell::DrawAbout(DWORD now)
    {
        DrawBackdrop(std::string(), now);   // crossfades with the previous screen
        DrawTopRight(L"XenonFin", L"Options");
        m_fonts.Draw(L"About", 34, 26, 30, xf::Regular, kWhite, 400, kShadow);
        const float px = 40, py = 70, pw = 560, ph = 330;
        DrawPanel(px, py, pw, ph, 1);
        DrawOptionTile("about", L"", L"", px + 16, py + 16, 150, 110, 1, 1, false);
        const float tx = px + 184;
        m_fonts.Draw(L"XenonFin", tx, py + 16, 30, xf::Bold, kWhite);
        m_fonts.Draw(L"A Jellyfin client for Xbox 360", tx, py + 54, 17, xf::Regular, kPanelText2, pw - 200);
        m_fonts.Draw((L"Build " + xf::Fonts::FromUtf8(__DATE__)).c_str(), tx, py + 78, 15, xf::Regular, kPanelText3);
        const std::string font = m_fonts.Name();
        wchar_t edges[96];
        swprintf_s(edges, L"640x480 (4:3) \x2022 edges L%d T%d R%d B%d", m_settings.safe[0], m_settings.safe[1],
                   m_settings.safe[2], m_settings.safe[3]);
        struct F { const wchar_t* label; std::wstring value; };
        F f[6] = {
            { L"Server", m_serverInfo.empty() ? std::wstring(L"Checking\x2026") : m_serverInfo },
            { L"Address", m_api ? Wide(m_api->Base()) : std::wstring(L"\x2014") },
            { L"Signed in as", m_host ? m_host->UserName() : std::wstring(L"\x2014") },
            { L"Screen", edges },
            { L"Playback", L"jellyfin360 engine \x2022 FFmpeg 0.6 \x2022 H.264 and AAC" },
            { L"Text", font.find("convection") != std::string::npos ? L"Convection (private build)"
                                                                     : L"Lato (SIL Open Font License)" } };
        float y = py + 142;
        for (int k = 0; k < 6; ++k, y += 22)
        {
            m_fonts.Draw(f[k].label, px + 20, y, 15, xf::Medium, kPanelText3);
            m_fonts.Draw(f[k].value.c_str(), px + 140, y, 15, xf::Regular, kWhite, pw - 160);
        }
        gfx::Rect(px + 16, y + 4, pw - 32, 1, 0x26FFFFFF);
        std::vector<std::wstring> lines;
        // Mention private Microsoft assets only when this run actually loaded them
        // (font_family=convection, SDK button images, Convection Symbol, sphere).
        const bool msFont = font.find("convection") != std::string::npos || m_symbols.Ready();
        bool msArt = m_sphere != NULL;
        for (int k = 0; k < 4; ++k) msArt = msArt || m_buttons[k] != NULL;
        std::wstring about = L"Built on jellyfin360 (GPLv3), FFmpeg and stb. Not affiliated with Microsoft or the "
                             L"Jellyfin project.";
        if (msFont || msArt)
            about += msFont && msArt ? L" This private build uses Microsoft fonts and button art for personal use only."
                   : msFont          ? L" This private build uses Microsoft fonts for personal use only."
                                     : L" This private build uses Microsoft button art for personal use only.";
        m_fonts.Wrap(about.c_str(), 14, xf::Regular, pw - 40, lines, 3);
        y += 12;
        for (size_t k = 0; k < lines.size(); ++k, y += 18)
            m_fonts.Draw(lines[k].c_str(), px + 20, y, 14, xf::Regular, kPanelText2, pw - 40);
        DrawLegend(false, true, false);
        DrawSphere(now);
    }

    void Shell::DrawCalibrate(DWORD now)
    {
        // Drawn in full-screen units: the rectangle IS the visible area.
        const ui::CalibrationState& c = *(const ui::CalibrationState*)m_calib;
        const ui::SafeRect r = ui::CalibrationRect(c, 640, 480);
        const float x = (float)r.x, y = (float)r.y, w = (float)r.w, h = (float)r.h;
        UseFull();
        gfx::Rect(0, 0, 640, 480, 0xFF050607);                       // hidden by the TV
        gfx::VGradient(x, y, w, h, 0xFF22303A, 0xFF101820);
        gfx::Blob(x + w * 0.5f, y + h * 0.35f, w * 0.6f, h * 0.4f, 0x186A7884);
        const DWORD green = 0xFF8BD046, white = 0xFFE8ECEF;
        const bool move = c.mode == ui::ModeMove;
        const float t = 3;
        gfx::Rect(x, y, w, t, move || c.selectedEdge == ui::EdgeTop ? green : white);
        gfx::Rect(x, y + h - t, w, t, move || c.selectedEdge == ui::EdgeBottom ? green : white);
        gfx::Rect(x, y, t, h, move || c.selectedEdge == ui::EdgeLeft ? green : white);
        gfx::Rect(x + w - t, y, t, h, move || c.selectedEdge == ui::EdgeRight ? green : white);
        // Arrows on the edge being moved.
        const float mx = x + w * 0.5f, my = y + h * 0.5f, a = 14;
        if (!move && c.selectedEdge == ui::EdgeLeft) { TriangleLeft(x + 8, my - a / 2, a, green); Triangle(x + 26, my - a / 2, a, green); }
        if (!move && c.selectedEdge == ui::EdgeRight) { TriangleLeft(x + w - 40, my - a / 2, a, green); Triangle(x + w - 22, my - a / 2, a, green); }
        if (!move && (c.selectedEdge == ui::EdgeTop || c.selectedEdge == ui::EdgeBottom))
        {
            const float ey = c.selectedEdge == ui::EdgeTop ? y + 8 : y + h - 22;
            gfx::RoundRect(mx - 14, ey, 28, 14, 7, green);
        }
        // Instructions in a panel in the middle of the area.
        const float pw = w - 60 < 400 ? w - 60 : 400, ph = 170;
        const float px = mx - pw / 2, py = my - ph / 2 - 10;
        DrawPanel(px, py, pw, ph, 1);
        m_fonts.Draw(L"Screen Edges", px + 18, py + 12, 22, xf::Medium, kWhite, pw - 36);
        std::vector<std::wstring> lines;
        m_fonts.Wrap(move ? L"Move the whole area with the D-pad until it is centred on your TV."
                          : L"Up and Down pick an edge. Left and Right move it until it sits right at the edge of your TV picture.",
                     15, xf::Regular, pw - 36, lines, 3);
        float ty = py + 44;
        for (size_t k = 0; k < lines.size(); ++k, ty += 19)
            m_fonts.Draw(lines[k].c_str(), px + 18, ty, 15, xf::Regular, kPanelText2, pw - 36);
        static const wchar_t* const names[4] = { L"Left", L"Top", L"Right", L"Bottom" };
        const int v[4] = { c.insets.left, c.insets.top, c.insets.right, c.insets.bottom };
        float vx = px + 18;
        for (int k = 0; k < 4; ++k)
        {
            const bool on = move || c.selectedEdge == k;
            vx += m_fonts.Draw(names[k], vx, py + ph - 52, 15, on ? xf::Medium : xf::Regular, on ? kGlossTop : kPanelText3) + 5;
            vx += m_fonts.Draw(Num(v[k]).c_str(), vx, py + ph - 52, 15, xf::Medium, kWhite) + 14;
        }
        // Legend inside the area (it must be visible to be useful).
        float lx = x + 24;
        const float ly = y + h - 44;
        struct E { int b; const wchar_t* t; };
        E e[4] = { { 0, L"Save" }, { 1, L"Cancel" }, { 2, move ? L"Edges" : L"Move all" }, { 3, L"Reset" } };
        for (int k = 0; k < 4; ++k)
        {
            DrawButton(e[k].b, lx, ly, 20);
            lx += 26;
            lx += m_fonts.Draw(e[k].t, lx, ly + 1, 16, xf::Regular, kWhite, 0, kShadow) + 16;
        }
        if (m_symbols.Ready())
        {
            lx += m_symbols.Draw(L"\x60", lx, ly - 2, 24, xf::Regular, kWhite) + 6;
            m_fonts.Draw(L"Faster", lx, ly + 1, 16, xf::Regular, kWhite, 0, kShadow);
        }
        UseSafe();
        (void)now;
    }

    void Shell::DrawConfirm()
    {
        UseFull();
        gfx::Rect(0, 0, 640, 480, 0xA8000000);
        UseSafe();
        const float w = 380, h = 176, x = (640 - w) / 2, y = (480 - h) / 2 - 16;
        DrawPanel(x, y, w, h, 1);
        m_fonts.Draw(L"Sign Out", x + 20, y + 14, 22, xf::Medium, kWhite);
        std::vector<std::wstring> lines;
        const std::wstring user = m_host ? m_host->UserName() : L"";
        m_fonts.Wrap((L"Sign " + user + L" out of Jellyfin on this console? You can sign in again from the next screen.").c_str(),
                     15, xf::Regular, w - 40, lines, 3);
        float ty = y + 46;
        for (size_t k = 0; k < lines.size(); ++k, ty += 19)
            m_fonts.Draw(lines[k].c_str(), x + 20, ty, 15, xf::Regular, kPanelText2, w - 40);
        static const wchar_t* const labels[2] = { L"Sign out", L"Cancel" };
        for (int k = 0; k < 2; ++k)
        {
            const float by = y + h - 72 + k * 32;
            const bool sel = k == m_confirmFocus;
            if (sel) DrawSelection(x + 14, by, w - 28, 29);
            else gfx::Rect(x + 20, by + 28, w - 40, 1, 0x26FFFFFF);
            m_fonts.Draw(labels[k], x + 26, by + 5, 16, sel ? xf::Medium : xf::Regular, kWhite);
        }
    }

    void Shell::DrawSignedOut(DWORD now)
    {
        DrawBackdrop(std::string(), now);   // crossfades with the previous screen
        DrawTopRight(L"XenonFin", L"Home");
        m_fonts.Draw(m_signingOut ? L"Signing out\x2026" : L"You're signed out", 34, 112, 32, xf::Regular, kWhite);
        const std::wstring user = m_host ? m_host->UserName() : L"";
        const std::wstring msg = m_homeError.empty()
            ? L"Press A to sign in again as " + user + L"."
            : Wide(m_homeError);
        m_fonts.Draw(msg.c_str(), 34, 156, 18, xf::Regular, kHeaderDim, 560, kShadow);
        if (!m_signingOut) DrawLegend(true, false, false, L"Sign In", L"Play", true, L"Other user");
        // (A without a saved password opens the login page too.)
        DrawSphere(now);
    }

    // Playback context: the season around the playing episode (Previous /
    // Next) and its audio and subtitle tracks (Audio / Subtitles buttons).
    static void PickTracks(const std::vector<Track>& audio, const std::vector<Track>& subs, int audioIndex,
                           int subIndex, bool subsOn, int& aSel, int& sSel)
    {
        aSel = 0;
        for (size_t i = 0; i < audio.size(); ++i)
            if (audioIndex >= 0 ? audio[i].index == audioIndex : audio[i].isDefault) { aSel = (int)i; break; }
        sSel = -1;
        if (subIndex == Jellyfin::SUBS_OFF || (subIndex == Jellyfin::SUBS_DEFAULT && !subsOn)) return;
        for (size_t i = 0; i < subs.size(); ++i)
            if (subIndex >= 0 ? subs[i].index == subIndex : subs[i].isDefault) { sSel = (int)i; break; }
    }

    struct StreamData { std::vector<Track> audio, subs; bool ok; };

    void Shell::LoadPlayContext(const Jellyfin::Item& item, int audioIndex, int subtitleIndex)
    {
        const int gen = ++m_pGen;
        m_ctrlOpen = false;
        m_ctrlFocus = 0;
        bool inList = false;
        for (size_t i = 0; i < m_pEpisodes.size(); ++i)
            if (m_pEpisodes[i].id == item.id) inList = true;
        if (!inList)
        {
            m_pEpisodes.clear();
            if (!m_lists.empty() && m_lists.back().parent.type == "season")
                for (size_t i = 0; i < m_lists.back().items.size(); ++i)
                    if (m_lists.back().items[i].id == item.id) { m_pEpisodes = m_lists.back().items; break; }
            if (m_pEpisodes.empty() && IsEpisode(item) && !item.seasonId.empty() && !item.seriesId.empty() && m_api)
            {
                Jellyfin::Item season;
                season.type = "season";
                season.id = item.seasonId;
                season.seriesId = item.seriesId;
                Jellyfin::Result* r = new Jellyfin::Result;
                Jellyfin::Client* api = m_api;
                m_tasks.Post([r, api, season]() { *r = api->Children(season, 0, 0); },
                             [this, r, gen]()
                             {
                                 if (gen == m_pGen && r->ok) m_pEpisodes = r->items;
                                 Log::Write("PLAY CONTEXT season episodes=%u", (unsigned)r->items.size());
                                 delete r;
                             });
            }
        }
        m_pAudio.clear();
        m_pSubs.clear();
        m_pAudioSel = 0;
        m_pSubSel = -1;
        if (m_details.loaded && m_details.item.id == item.id)
        {
            m_pAudio = m_details.audio;
            m_pSubs = m_details.subs;
            PickTracks(m_pAudio, m_pSubs, audioIndex, subtitleIndex, m_settings.subtitles != 0, m_pAudioSel, m_pSubSel);
            return;
        }
        if (!m_api) return;
        StreamData* d = new StreamData;
        d->ok = false;
        Jellyfin::Client* api = m_api;
        const std::string id = item.id;
        const bool subsOn = m_settings.subtitles != 0;
        m_tasks.Post(
            [d, api, id]()
            {
                Http::Response resp = Http::Get(api->Base() + "/Items/" + id + "?userId=" + api->UserId() +
                                                "&Fields=MediaStreams", api->Headers());
                Json::Value j;
                std::string err;
                if (resp.status != 200 || !Json::Parse(resp.body, j, err)) return;
                const Json::Value& streams = j["MediaStreams"];
                for (size_t i = 0; i < streams.Size(); ++i)
                {
                    const Json::Value& s = streams[i];
                    const std::string type = s["Type"].Str();
                    if (type != "Audio" && type != "Subtitle") continue;
                    Track t = { s["DisplayTitle"].WStr(), s["IsDefault"].Bool(), s["Index"].Int(-1) };
                    (type == "Audio" ? d->audio : d->subs).push_back(t);
                }
                d->ok = true;
            },
            [this, d, gen, audioIndex, subtitleIndex, subsOn]()
            {
                if (gen == m_pGen && d->ok)
                {
                    m_pAudio = d->audio;
                    m_pSubs = d->subs;
                    PickTracks(m_pAudio, m_pSubs, audioIndex, subtitleIndex, subsOn, m_pAudioSel, m_pSubSel);
                }
                Log::Write("PLAY CONTEXT tracks ok=%d audio=%u subs=%u", d->ok ? 1 : 0, (unsigned)d->audio.size(),
                           (unsigned)d->subs.size());
                delete d;
            });
    }

    // ------------------------------------------------------ playback controls

    // Buttons (UI_SPEC "Playback controls"): 0 Pause/Play, 1 Previous,
    // 2 Rewind, 3 Stop, 4 Fast forward, 5 Next, 6 Chapters, 7 Audio,
    // 8 Subtitles (in place of the spec's "More"), 9 Info, 10 Volume (A mutes).
    static const int kControls = 11;

    int Shell::EpisodeOffset(int dir) const
    {
        for (size_t i = 0; i < m_pEpisodes.size(); ++i)
            if (m_pEpisodes[i].id == m_nowPlaying.id)
            {
                const int j = (int)i + dir;
                return j >= 0 && j < (int)m_pEpisodes.size() ? j : -1;
            }
        return -1;
    }

    bool Shell::ControlEnabled(int b) const
    {
        if (m_live) return b == 3 || b == 9 || b == 10;   // Live TV: Stop, Info, Volume (no pause or seeking)
        switch (b)
        {
        case 1: return EpisodeOffset(-1) >= 0;
        case 5: return EpisodeOffset(1) >= 0;
        case 6: return false;   // Jellyfin chapters not read yet
        case 7: return m_pAudio.size() > 1;
        case 8: return !m_pSubs.empty();
        default: return true;
        }
    }

    std::wstring Shell::ControlLabel(int b, bool paused) const
    {
        switch (b)
        {
        case 0: return paused ? L"Play" : L"Pause";
        case 1:
        {
            const int j = EpisodeOffset(-1);
            return j >= 0 ? L"Previous: " + m_pEpisodes[j].title : L"Previous episode";
        }
        case 2: return L"Rewind 30 seconds";
        case 3: return L"Stop";
        case 4: return L"Fast forward 30 seconds";
        case 5:
        {
            const int j = EpisodeOffset(1);
            return j >= 0 ? L"Next: " + m_pEpisodes[j].title : L"Next episode";
        }
        case 6: return L"Chapters";
        case 7:
            if (m_pAudio.empty()) return L"Audio";
            return L"Audio: " + m_pAudio[m_pAudioSel].text;
        case 8:
            if (m_pSubs.empty()) return L"Subtitles: none";
            return L"Subtitles: " + (m_pSubSel < 0 ? std::wstring(L"Off") : m_pSubs[m_pSubSel].text);
        case 9: return m_playInfo ? L"Hide playback info" : L"Show playback info";
        default: return m_muted ? L"Volume: muted (A)" : L"Volume " + Num(m_volume) + L"  (Up/Down)";
        }
    }

    void Shell::ActivateControl(int b, DWORD now)
    {
        if (!m_host || !ControlEnabled(b)) return;
        Log::Write("CONTROL %d '%s'", b, Ascii(ControlLabel(b, false)).c_str());
        const int audio = m_pAudio.empty() ? -1 : m_pAudio[m_pAudioSel].index;
        switch (b)
        {
        case 0: m_host->PlayerCommand(CMD_PAUSE); break;
        case 2: m_host->PlayerCommand(CMD_SEEK, -30); break;
        case 4: m_host->PlayerCommand(CMD_SEEK, 30); break;
        case 3: m_ctrlOpen = false; m_host->PlayerCommand(CMD_STOP); break;
        case 1:
        case 5:
        {
            const Jellyfin::Item next = m_pEpisodes[EpisodeOffset(b == 1 ? -1 : 1)];
            Play(next, next.viewOffsetMs > 0 ? next.viewOffsetMs / 1000.0 : 0.0);
            break;
        }
        case 7:
            m_pAudioSel = (m_pAudioSel + 1) % (int)m_pAudio.size();
            m_host->PlayerCommand(CMD_TRACKS, m_pAudio[m_pAudioSel].index,
                                  m_pSubSel >= 0 ? m_pSubs[m_pSubSel].index : (int)Jellyfin::SUBS_OFF);
            break;
        case 8:
        {
            const int n = (int)m_pSubs.size() + 1;   // Off + every track
            m_pSubSel = ((m_pSubSel + 2) % n) - 1;
            m_host->PlayerCommand(CMD_TRACKS, audio,
                                  m_pSubSel >= 0 ? m_pSubs[m_pSubSel].index : (int)Jellyfin::SUBS_OFF);
            break;
        }
        case 9: m_playInfo = !m_playInfo; m_host->PlayerCommand(CMD_INFO, m_playInfo ? 1 : 0); break;
        case 10:
            m_muted = !m_muted;
            m_host->PlayerCommand(CMD_VOLUME, m_muted ? 0 : m_volume);
            m_osdKind = 1;
            m_osdTick = now;
            break;
        }
        (void)now;
    }

    void Shell::RemoteInfo()
    {
        if (m_kb || m_transPending || m_confirm) return;
        const Jellyfin::Item* it = NULL;
        if (m_screen == HOME && m_homeLoaded && !m_rows.empty() && !m_rows[m_row].items.empty())
            it = &m_rows[m_row].items[m_rows[m_row].focus];
        else if (m_screen == LIST && !m_lists.empty() && !m_lists.back().items.empty())
            it = &m_lists.back().items[m_lists.back().focus];
        if (it && it->Playable()) Activate(*it);   // the details screen
    }

    void Shell::RemoteHome()
    {
        if (m_kb || m_transPending || m_confirm || !m_homeLoaded) return;
        if (m_screen == HOME || m_screen == SIGNED_OUT || m_screen == CALIBRATE) return;
        Transition([this]() { m_lists.clear(); m_screen = HOME; }, GetTickCount());
    }

    void Shell::TogglePlayInfo()
    {
        m_playInfo = !m_playInfo;
        if (m_host) m_host->PlayerCommand(CMD_INFO, m_playInfo ? 1 : 0);
    }

    void Shell::ChangeVolume(int delta, DWORD now)
    {
        m_volume += delta;
        if (m_volume < 0) m_volume = 0;
        if (m_volume > 100) m_volume = 100;
        m_muted = false;
        if (m_host) m_host->PlayerCommand(CMD_VOLUME, m_volume);
        m_osdKind = 1;
        m_osdTick = now;
    }

    bool Shell::PlaybackInput(WORD pressed, WORD held, DWORD now)
    {
        // Volume (Up/Down, also the remote's): one step per press; held, it
        // repeats after 400 ms and speeds up (1, then 2, then 4 per step).
        int vdir = 0;
        if (pressed & XINPUT_GAMEPAD_DPAD_UP) vdir = 1;
        if (pressed & XINPUT_GAMEPAD_DPAD_DOWN) vdir = -1;
        if (vdir)
        {
            int step = 1;
            if (vdir == m_volDir && now - m_volLast < 300)   // remote repeats / quick taps
            {
                const DWORD held_ms = now - m_volStart;
                step = held_ms < 1500 ? 1 : held_ms < 3000 ? 2 : 4;
            }
            else { m_volDir = vdir; m_volStart = now; }
            m_volLast = m_volRep = now;
            ChangeVolume(vdir * step, now);
        }
        else if (held & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN))
        {
            const int hd = (held & XINPUT_GAMEPAD_DPAD_UP) ? 1 : -1;
            const DWORD held_ms = now - m_volStart;
            if (hd == m_volDir && held_ms >= 400 && now - m_volRep >= 90)
            {
                m_volRep = m_volLast = now;
                ChangeVolume(hd * (held_ms < 1500 ? 1 : held_ms < 3000 ? 2 : 4), now);
            }
        }
        if (m_volume != m_volLogged && now - m_volLogTick >= 1000)   // <= 1 Hz
        {
            Log::Write("VOLUME %d", m_volume);
            m_volLogged = m_volume;
            m_volLogTick = now;
        }
        const WORD keys = pressed & (WORD)~(XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN);
        if (m_music) return MusicInput(keys, held, now) || vdir != 0;   // Now Playing screen
        if (m_live && !m_ctrlOpen &&
            (keys & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT |
                     XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)))
        {
            BarPoke(now);   // Live TV: no pause or seeking, the bar shows the channel
            return true;
        }
        if (m_ctrlOpen && !pressed && !held && now - m_ctrlPoke > 5000)
        {
            m_ctrlOpen = false;   // auto-hide after 5 s without a press
            Log::Write("CONTROLS hide (idle)");
        }
        if (!m_ctrlOpen)
        {
            if (keys & XINPUT_GAMEPAD_START)   // controller Start, remote DVD Menu
            {
                m_ctrlOpen = true;
                m_ctrlPoke = now;
                BarPoke(now);
                if (!ControlEnabled(m_ctrlFocus))
                    for (m_ctrlFocus = 0; m_ctrlFocus < kControls - 1 && !ControlEnabled(m_ctrlFocus); ++m_ctrlFocus) {}
                Log::Write("CONTROLS open");
                return true;
            }
            if (keys & XINPUT_GAMEPAD_B)
            {
                // A visible bar goes away first; the next B stops playback.
                if (m_barAlpha > 0.05f && !m_barDismissed)
                {
                    m_barDismissed = true;
                    m_barPoke = 0;
                    Log::Write("BAR hide (B)");
                    return true;
                }
                return false;
            }
            // Presses that show the bar; Y/X/Up/Down (display, info, volume) do not.
            if (keys & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT |
                        XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))
                BarPoke(now);
            // Shortcuts while the controls are closed (spec): LB/RB -30/+30 s.
            if (m_host && (keys & XINPUT_GAMEPAD_LEFT_SHOULDER)) { m_host->PlayerCommand(CMD_SEEK, -30); return true; }
            if (m_host && (keys & XINPUT_GAMEPAD_RIGHT_SHOULDER)) { m_host->PlayerCommand(CMD_SEEK, 30); return true; }
            return vdir != 0;   // volume keys are ours
        }
        if (!keys && !vdir) return false;
        m_ctrlPoke = now;
        BarPoke(now);
        int d = 0;
        if (keys & XINPUT_GAMEPAD_DPAD_RIGHT) d = 1;
        if (keys & XINPUT_GAMEPAD_DPAD_LEFT) d = -1;
        if (d)
        {
            // Skip dimmed buttons; stop at the ends.
            for (int f = m_ctrlFocus + d; f >= 0 && f < kControls; f += d)
                if (ControlEnabled(f)) { m_ctrlFocus = f; break; }
        }
        if (keys & XINPUT_GAMEPAD_A) ActivateControl(m_ctrlFocus, now);
        if (keys & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START))
        {
            m_ctrlOpen = false;
            Log::Write("CONTROLS hide");
        }
        if (m_host && !m_live && (keys & XINPUT_GAMEPAD_LEFT_SHOULDER)) m_host->PlayerCommand(CMD_SEEK, -30);
        if (m_host && !m_live && (keys & XINPUT_GAMEPAD_RIGHT_SHOULDER)) m_host->PlayerCommand(CMD_SEEK, 30);
        return true;
    }

    // Now Playing (music): Left/Right pick a control, A uses it, LB/RB
    // previous/next song, Y play/pause, Up/Down volume (PlaybackInput), B
    // leaves (the app stops and the menu comes back).
    bool Shell::MusicInput(WORD keys, WORD held, DWORD now)
    {
        (void)held;
        if (!m_host) return false;
        if (keys & XINPUT_GAMEPAD_B) return false;
        if ((keys & XINPUT_GAMEPAD_DPAD_RIGHT) && m_musFocus < 4) ++m_musFocus;
        if ((keys & XINPUT_GAMEPAD_DPAD_LEFT) && m_musFocus > 0) --m_musFocus;
        int act = -1;
        if (keys & XINPUT_GAMEPAD_A) act = m_musFocus;
        if (keys & XINPUT_GAMEPAD_Y) act = 0;
        if (keys & XINPUT_GAMEPAD_LEFT_SHOULDER) act = 1;
        if (keys & XINPUT_GAMEPAD_RIGHT_SHOULDER) act = 3;
        if (act >= 0) Log::Write("MUSIC control %d", act);
        switch (act)
        {
        case 0: m_host->PlayerCommand(CMD_PAUSE); break;
        case 1: if (!MusicNext(-1) && !m_queue.empty()) Play(m_queue[m_queuePos], 0.0); break;   // first song: again
        case 2: m_host->PlayerCommand(CMD_STOP); break;
        case 3: MusicNext(1); break;
        case 4:
            m_muted = !m_muted;
            m_host->PlayerCommand(CMD_VOLUME, m_muted ? 0 : m_volume);
            m_osdKind = 1;
            m_osdTick = now;
            break;
        }
        return true;
    }

    void Shell::RenderMusic(const PlayState& st, DWORD now)
    {
        if (!m_fonts.Ready()) return;
        // Drawn like a floor screen (dark legend) whatever menu is behind it;
        // long names keep scrolling while the song plays.
        struct Keep { Screen& s; Screen old; int& r; int oldR; Keep(Screen& s_, int& r_) : s(s_), old(s_), r(r_), oldR(r_) { s = HOME; r = 0; } ~Keep() { s = old; r = oldR; } } keep(m_screen, m_marqueeRepeats);
        UseSafe();
        gfx::SetAlpha(1);
        DrawBackground();
        DrawTopRight(L"XenonFin", L"Music");
        m_fonts.Draw(L"Now Playing", 34, 26, 30, xf::Regular, kWhite, 400, kShadow);
        const float px = 40, py = 70, pw = 560, ph = 330;
        DrawPanel(px, py, pw, ph, 1);
        const Jellyfin::Item& np = m_nowPlaying;
        // Left: controls (Play/Pause, Previous, Stop, Next, Volume).
        const float cx0 = px + 12, cy0 = py + 12, bw = 44, bh = 30, gap = 5;
        static const int icons[5] = { 0, 1, 3, 5, 10 };   // DrawControlIcon ids
        for (int b = 0; b < 5; ++b)
        {
            const float x = cx0 + b * (bw + gap);
            const bool focus = b == m_musFocus;
            DWORD hole;
            if (focus) { DrawSelection(x, cy0, bw, bh); hole = 0xFF5EA41A; }
            else
            {
                gfx::RoundRect(x - 1, cy0 - 1, bw + 2, bh + 2, 5, 0xFF3A444C);
                gfx::RoundRect(x, cy0, bw, bh, 4, 0xFF2A3036, 0xFF1B1F23);
                hole = 0xFF23282D;
            }
            const bool off = (b == 1 && m_queuePos <= 0 && m_queue.size() <= 1) || (b == 3 && m_queuePos + 1 >= (int)m_queue.size());
            DrawControlIcon(icons[b], x + bw * 0.5f, cy0 + bh * 0.5f, focus ? kWhite : (off ? 0x50D8DDE1 : 0xFFD8DDE1), hole,
                            st.paused);
        }
        static const wchar_t* const names[5] = { L"", L"Previous song", L"Stop", L"Next song", L"" };
        std::wstring label = m_musFocus == 0 ? (st.paused ? L"Play" : L"Pause")
                           : m_musFocus == 4 ? (m_muted ? std::wstring(L"Volume: muted") : L"Volume " + Num(m_volume) + L"  (Up/Down)")
                           : names[m_musFocus];
        m_fonts.Draw(label.c_str(), cx0, cy0 + bh + 8, 14, xf::Regular, kPanelText2, 240);
        // The card: artist, title, album, progress, then the cover (own proportions).
        const float kx = px + 12, ky = py + 70, kw = 244, kh = ph - 82;
        gfx::RoundPanel(kx, ky, kw, kh, 4, 0xFF1F2932, 0xFF10171D, 0xFF3C4A55, 1);
        const float tx = kx + 12, tw = kw - 24;
        DrawMarquee(np.grandparentTitle, tx, ky + 10, 14, xf::Regular, kPanelText2, tw, m_trackSince, now);
        gfx::NoClip();
        DrawMarquee(np.title, tx, ky + 27, 19, xf::Medium, kWhite, tw, m_trackSince, now);
        gfx::NoClip();
        DrawMarquee(np.parentTitle, tx, ky + 51, 14, xf::Regular, kPanelText3, tw, m_trackSince, now);
        gfx::NoClip();
        const double dur = st.duration > 0 ? st.duration : np.durationMs / 1000.0;
        const float pct = dur > 0 ? Clamp01((float)(st.position / dur)) : 0;
        const float barY = ky + 76, barW = tw - 78;
        gfx::RoundRect(tx, barY, barW, 8, 4, 0xFF050708);
        gfx::RoundRect(tx + 1, barY + 1, barW - 2, 6, 3, 0xFF3A3F44, kTrack);
        if (pct > 0.01f) gfx::RoundRect(tx + 1, barY + 1, (barW - 2) * pct, 6, 3, kFillTop, kFillBottom);
        const std::wstring times = st.loading ? std::wstring(L"\x2026") : Clock(st.position) + L" / " + Clock(dur);
        const float timesW = m_fonts.Width(times.c_str(), 13, xf::Regular);
        m_fonts.Draw(times.c_str(), tx + tw - timesW, barY - 4, 13, xf::Regular, kPanelText2);
        const float ay = barY + 18, ah = ky + kh - 10 - ay;
        IDirect3DTexture9* art = m_images.Get(MusicArt(np), 300, -300, 0);
        if (art) DrawFit(art, tx, ay, tw, ah, 0xFFFFFFFF);
        else
        {
            const float s = ah < tw ? ah : tw;
            gfx::RoundRect(tx + (tw - s) * 0.5f, ay, s, s, 3, 0xFF2A333B, 0xFF171D22);
            DrawOptionIcon("albums", tx + tw * 0.5f, ay + s * 0.5f, s * 0.4f, 0.5f, 1);
        }
        // Right: the queue (current song highlighted), "n of N" at the bottom.
        const float qx = px + 270, qy = py + 12, qw = pw - 282, rowH = 28;
        m_fonts.Draw(L"Queue", qx + 6, qy + 2, 18, xf::Medium, kWhite);
        const int n = (int)m_queue.size();
        const int visible = 9;
        int top = m_queuePos - 3;
        if (top > n - visible) top = n - visible;
        if (top < 0) top = 0;
        const float ry0 = qy + 32;
        for (int i = top; i < n && i < top + visible; ++i)
        {
            const float y = ry0 + (i - top) * rowH;
            const bool cur = i == m_queuePos;
            if (cur) DrawSelection(qx, y, qw, rowH - 2);
            else gfx::Rect(qx + 6, y + rowH - 2, qw - 12, 1, 0x20FFFFFF);
            const Jellyfin::Item& q = m_queue[i];
            const std::wstring d = q.durationMs ? Clock(q.durationMs / 1000.0) : std::wstring();
            const float dw = m_fonts.Width(d.c_str(), 13, xf::Regular);
            float x = qx + 8;
            if (cur)
            {
                // Level bars beside the playing song (still while paused).
                for (int k = 0; k < 3; ++k)
                {
                    const float hgt = st.paused ? 4.0f : 4 + 6 * fabsf(sinf((now + k * 230) / 180.0f));
                    gfx::Rect(x + k * 4, y + 19 - hgt, 3, hgt, kWhite);
                }
                x += 16;
            }
            if (cur)
            {
                DrawMarquee(q.title, x, y + 5, 15, xf::Medium, kWhite, qx + qw - 14 - dw - x, m_trackSince, now);
                gfx::NoClip();
            }
            else m_fonts.Draw(q.title.c_str(), x, y + 5, 15, xf::Regular, 0xFFD8DEE2, qx + qw - 14 - dw - x);
            m_fonts.Draw(d.c_str(), qx + qw - 8 - dw, y + 6, 13, xf::Regular, cur ? 0xFFE8F5D8 : kPanelText3);
        }
        const std::wstring count = Num(m_queuePos + 1) + L" of " + Num(n);
        const float cw = m_fonts.Width(count.c_str(), 15, xf::Regular);
        m_fonts.Draw(count.c_str(), qx + qw - 8 - cw, py + ph - 26, 15, xf::Regular, kPanelText2);
        const float lx = DrawLegend(true, true, true, L"Select", st.paused ? L"Play" : L"Pause");
        DrawSymbolHint(lx, L"\x5F\x60", L"Previous / Next");
        DrawSphere(now);
        DrawOsd(now);
    }

    // Grey NXE box, top right: the display mode or the volume (2 s, then fades).
    void Shell::DrawOsd(DWORD now)
    {
        if (!m_osdTick) return;
        const DWORD age = now - m_osdTick;
        if (age > 2300) return;
        const float a = age < 2000 ? 1.0f : 1 - (age - 2000) / 300.0f;
        UseSafe();
        const float w = 168, x = 604 - w, y = 30, h = m_osdKind ? 50.0f : 34.0f;
        gfx::RoundPanel(x, y, w, h, 5, Alpha(0xF0646C73, a), Alpha(0xF03E454B, a), Alpha(0xFF8A939A, a), 1);
        gfx::VGradient(x + 1, y + 1, w - 2, h * 0.45f, Alpha(0x30FFFFFF, a), 0x00FFFFFF);
        if (m_osdKind == 0)
        {
            m_fonts.Draw(m_osdText.c_str(), x + 14, y + 7, 18, xf::Medium, Alpha(kWhite, a), w - 28);
            return;
        }
        const std::wstring num = m_muted ? std::wstring(L"Muted") : Num(m_volume);
        m_fonts.Draw(L"Volume", x + 14, y + 6, 17, xf::Medium, Alpha(kWhite, a));
        const float nw = m_fonts.Width(num.c_str(), 17, xf::Medium);
        m_fonts.Draw(num.c_str(), x + w - 14 - nw, y + 6, 17, xf::Medium, Alpha(kWhite, a));
        const float bx = x + 14, bw = w - 28, by = y + 33, bh = 7;
        gfx::RoundRect(bx, by, bw, bh, 3.5f, Alpha(0xFF23282D, a));
        const float pct = m_muted ? 0 : m_volume / 100.0f;
        if (pct > 0.01f) gfx::RoundRect(bx, by, bw * pct, bh, 3.5f, Alpha(kFillTop, a), Alpha(kFillBottom, a));
    }
    void Shell::DrawControlIcon(int b, float cx, float cy, DWORD c, DWORD hole, bool paused)
    {
        switch (b)
        {
        case 0:
            if (paused) Triangle(cx - 5, cy - 7, 14, c);
            else { gfx::Rect(cx - 5, cy - 6, 4, 12, c); gfx::Rect(cx + 1, cy - 6, 4, 12, c); }
            break;
        case 1: gfx::Rect(cx - 7, cy - 6, 2, 12, c); TriangleLeft(cx - 5, cy - 6, 12, c); break;
        case 2: TriangleLeft(cx - 9, cy - 5, 10, c); TriangleLeft(cx - 1, cy - 5, 10, c); break;
        case 3: gfx::RoundRect(cx - 5, cy - 5, 10, 10, 1.5f, c); break;
        case 4: Triangle(cx - 8, cy - 5, 10, c); Triangle(cx, cy - 5, 10, c); break;
        case 5: Triangle(cx - 5, cy - 6, 12, c); gfx::Rect(cx + 5, cy - 6, 2, 12, c); break;
        case 6:
            // A film frame with perforations.
            gfx::RoundRect(cx - 9, cy - 6, 18, 12, 1.5f, c);
            gfx::Rect(cx - 5, cy - 4, 10, 8, hole);
            for (int k = 0; k < 3; ++k)
            {
                gfx::Rect(cx - 8, cy - 4.5f + k * 3.5f, 2, 1.5f, hole);
                gfx::Rect(cx + 6, cy - 4.5f + k * 3.5f, 2, 1.5f, hole);
            }
            break;
        case 7:
            // Speaker and two waves.
            gfx::Rect(cx - 8, cy - 2.5f, 3, 5, c);
            TriangleLeft(cx - 8, cy - 6, 12, c);
            gfx::Clip(cx + 1, cy - 9, 10, 18);
            gfx::Ring(cx - 1, cy, 5, 5, c);
            gfx::Ring(cx - 1, cy, 8.5f, 8.5f, c);
            gfx::NoClip();
            break;
        case 8:
            // A screen with two subtitle lines.
            gfx::RoundRect(cx - 9, cy - 6, 18, 12, 2, c);
            gfx::RoundRect(cx - 7.5f, cy - 4.5f, 15, 9, 1.5f, hole);
            gfx::Rect(cx - 6, cy, 7, 1.6f, c);
            gfx::Rect(cx + 2.5f, cy, 3.5f, 1.6f, c);
            gfx::Rect(cx - 6, cy + 2.4f, 12, 1.6f, c);
            break;
        case 10:
            // Volume: speaker with level bars.
            gfx::Rect(cx - 9, cy - 2.5f, 3, 5, c);
            TriangleLeft(cx - 9, cy - 5, 10, c);
            for (int k = 0; k < 3; ++k)
                gfx::Rect(cx + 1 + k * 3.2f, cy + 4 - (k + 1) * 3.0f, 2, (k + 1) * 3.0f, c);
            break;
        default:
            // An "i" in a ring.
            gfx::RoundRect(cx - 7, cy - 7, 14, 14, 7, c);
            gfx::RoundRect(cx - 5.5f, cy - 5.5f, 11, 11, 5.5f, hole);
            gfx::Rect(cx - 1, cy - 4, 2, 2, c);
            gfx::Rect(cx - 1, cy - 1, 2, 5, c);
            break;
        }
    }

    // ---------------------------------------------------------- playback bar

    void Shell::RenderPlaybackBar(const PlayState& st, DWORD now)
    {
        if (!m_fonts.Ready()) return;
        // Visible while paused, loading, seeking or in the controls, and for
        // 4 s after any press.
        DrawOsd(now);
        const bool want = !m_barDismissed &&
                          (st.paused || st.loading || st.pendingSeek != 0 || m_ctrlOpen || now - m_barPoke < 4000);
        const float dt = m_barTick ? (now - m_barTick) / 200.0f : 1;
        m_barTick = now;
        m_barAlpha = Clamp01(m_barAlpha + (want ? dt : -dt));
        if (m_barAlpha <= 0) return;
        const float a = m_barAlpha;
        // Edge-to-edge bar over the bottom of the screen (full screen, under
        // the overscan too); its contents stay inside the safe area.
        const float y0 = 350;
        UseFull();
        const float fy0 = FullY(y0);
        gfx::VGradient(0, fy0 - 24, 640, 24, 0x00000000, Alpha(0x70000000, a));
        gfx::VGradient(0, fy0, 640, 480 - fy0, Alpha(0xE8222A31, a), Alpha(0xF80B0F13, a));
        gfx::Rect(0, fy0, 640, 1, Alpha(0x70FFFFFF, a));
        gfx::VGradient(0, fy0 + 1, 640, 16, Alpha(0x1CFFFFFF, a), 0x00FFFFFF);
        UseSafe();
        const Jellyfin::Item& np = m_nowPlaying;
        const bool ep = IsEpisode(np);
        const std::wstring title = ep && !np.grandparentTitle.empty() ? np.grandparentTitle : np.title;
        std::wstring sub;
        if (m_live) sub = (np.subtitle.empty() ? std::wstring() : L"Channel " + np.subtitle + L" \x2022 ") + L"Live TV";
        else if (ep)
        {
            if (np.parentIndex || np.index) sub = L"S" + Num(np.parentIndex) + L"E" + Num(np.index) + L" ";
            sub += np.title;
        }
        else if (np.year) sub = Num(np.year);
        // State icon.
        const float ix = 36, iy = y0 + 13;
        if (st.paused) { gfx::Rect(ix, iy, 6, 20, Alpha(kWhite, a)); gfx::Rect(ix + 10, iy, 6, 20, Alpha(kWhite, a)); }
        else Triangle(ix + 1, iy, 20, Alpha(kWhite, a));
        const float tx = 64;
        // Times on the right; the seek target replaces "elapsed" while seeking.
        const double dur = st.duration > 0 ? st.duration : 0;
        double shown = st.position;
        if (st.pendingSeek) { shown += st.pendingSeek; if (shown < 0) shown = 0; if (dur > 0 && shown > dur) shown = dur; }
        std::wstring times = st.loading && !st.pendingSeek ? std::wstring(L"Loading\x2026") : Clock(shown) + L" / " + Clock(dur);
        if (m_live && !st.loading) times = L"LIVE";
        const float timesW = m_fonts.Width(times.c_str(), 16, xf::Regular);
        m_fonts.Draw(times.c_str(), 604 - timesW, y0 + 14, 16, m_live ? xf::Medium : xf::Regular,
                     Alpha(st.pendingSeek || (m_live && !st.loading) ? kGlossTop : kPanelText2, a));
        if (st.pendingSeek)
        {
            wchar_t b[32];
            swprintf_s(b, L"%s%s", st.pendingSeek > 0 ? L"+" : L"\x2212", Clock(abs(st.pendingSeek)).c_str());
            const float w = m_fonts.Width(b, 16, xf::Medium);
            m_fonts.Draw(b, 604 - timesW - w - 12, y0 + 14, 16, xf::Medium, Alpha(kGlossTop, a));
        }
        m_fonts.Draw(title.c_str(), tx, y0 + 7, 24, xf::Bold, Alpha(kWhite, a), 604 - timesW - 90 - tx);
        m_fonts.Draw(sub.c_str(), tx, y0 + 35, 16, xf::Regular, Alpha(kPanelText2, a), 540);
        // DVD-style controls row (A6) inside the bar: a dark rounded tray of
        // ten buttons; the focused one is green gloss while the controls are open.
        const float bw = 34, bh = 28, gap = 4, bx0 = 36, by = y0 + 60;
        const float trayW = kControls * bw + (kControls - 1) * gap + 10;
        gfx::RoundPanel(bx0 - 5, by - 5, trayW, bh + 10, 9, Alpha(0xC0161B1F, a), Alpha(0xC00B0F12, a),
                        Alpha(0xFF3A444C, a), 1);
        for (int b = 0; b < kControls; ++b)
        {
            const float x = bx0 + b * (bw + gap);
            const bool focus = m_ctrlOpen && b == m_ctrlFocus;
            const bool on = ControlEnabled(b);
            DWORD hole;
            if (focus)
            {
                gfx::SetAlpha(a);
                DrawSelection(x, by, bw, bh);
                gfx::SetAlpha(1);
                hole = Alpha(0xFF5EA41A, a);
            }
            else
            {
                gfx::RoundRect(x - 1, by - 1, bw + 2, bh + 2, 5, Alpha(0xFF3A444C, a));
                gfx::RoundRect(x, by, bw, bh, 4, Alpha(0xFF2A3036, a), Alpha(0xFF1B1F23, a));
                hole = Alpha(0xFF23282D, a);
            }
            const DWORD c = Alpha(focus ? kWhite : 0xFFD8DDE1, a * (on ? 1.0f : 0.32f));
            DrawControlIcon(b, x + bw * 0.5f, by + bh * 0.5f, c, hole, st.paused);
        }
        // The focused button's name (or how to open the controls) beside the tray.
        const float lx = bx0 + trayW + 6;
        if (m_ctrlOpen)
            m_fonts.Draw(ControlLabel(m_ctrlFocus, st.paused).c_str(), lx, by + 6, 14, xf::Medium, Alpha(kWhite, a),
                         604 - lx);
        else
            m_fonts.Draw(L"Start: controls", lx, by + 6, 14, xf::Regular, Alpha(kPanelText3, a), 604 - lx);
        // Progress track with green fill, playhead and seek-target ghost (none on Live TV).
        if (m_live) return;
        const float px = 36, pw = 568, py = y0 + 104, ph = 7;
        const float pct = dur > 0 ? Clamp01((float)(st.position / dur)) : 0;
        gfx::RoundRect(px - 1, py - 1, pw + 2, ph + 2, 4.5f, Alpha(0xFF050708, a));
        gfx::RoundRect(px, py, pw, ph, 3.5f, Alpha(0xFF3A3F44, a), Alpha(kTrack, a));
        if (pct > 0.005f) gfx::RoundRect(px, py, pw * pct, ph, 3.5f, Alpha(kFillTop, a), Alpha(kFillBottom, a));
        if (st.pendingSeek && dur > 0)
        {
            const float tp = Clamp01((float)(shown / dur));
            gfx::RoundRect(px + pw * tp - 6, py - 3, 12, 13, 6, Alpha(0x90FFFFFF, a));
        }
        gfx::RoundRect(px + pw * pct - 6, py - 3, 12, 13, 6, Alpha(0xFFFFFFFF, a), Alpha(0xFFC4CCD2, a));
    }
}

// ------------------------------------------------------------ login page (U9)
// Appended to nxe_ui.cpp (it shares the drawing helpers above).
#include "JellyfinAuth.h"

namespace nxe
{
    enum { KB_USER = 1, KB_PASS = 2, KB_SERVER = 3 };

    namespace
    {
        std::string Narrow(const std::wstring& w)
        {
            std::string s;
            for (size_t i = 0; i < w.size(); ++i) if (w[i] > 32 && w[i] < 127) s += (char)w[i];
            return s;
        }

        // "192.0.2.10" -> http://192.0.2.10:8096 first, then as typed.
        std::vector<std::string> ServerCandidates(std::string s)
        {
            std::vector<std::string> out;
            while (!s.empty() && s[s.size() - 1] == '/') s.erase(s.size() - 1);
            if (s.empty()) return out;
            const bool scheme = s.find("://") != std::string::npos;
            const std::string full = scheme ? s : "http://" + s;
            const size_t hostStart = full.find("://") + 3;
            const size_t slash = full.find('/', hostStart);
            const std::string host = full.substr(hostStart, slash == std::string::npos ? std::string::npos : slash - hostStart);
            if (host.find(':') == std::string::npos && full.compare(0, 7, "http://") == 0)
            {
                std::string withPort = full;
                withPort.insert(hostStart + host.size(), ":8096");   // Jellyfin's default port
                out.push_back(withPort);
            }
            out.push_back(full);
            return out;
        }

        struct DiscoveryData { std::vector<std::pair<std::wstring, std::string> > found; int sent; int error; };
        struct CheckData
        {
            std::vector<std::string> urls;
            std::string ok, error;
            JellyfinAuth::ServerInfo info;
        };
        struct QcData
        {
            JellyfinAuth::QuickConnect qc;
            JellyfinAuth::PinState state;
            JellyfinAuth::Session session;
            bool ok;
            std::string error;
        };
    }

    void Shell::StartLogin(Host* host, const std::string& server, const std::string& message)
    {
        m_host = host;
        m_screen = LOGIN;
        m_loginStep = 0;
        m_loginFocus = 0;
        m_loginMsg = Wide(message);
        m_loginUser = host ? host->UserName() : std::wstring();
        m_loginPass.clear();
        m_loginBusy = false;
        m_loginAction = 0;
        m_qcPolling = false;
        m_loginFound.clear();
        Log::Write("LOGIN start server='%s' reason='%s'", server.c_str(), message.c_str());
        DiscoverServers();
        if (!server.empty()) CheckServer(server);
    }

    // Jellyfin auto-discovery: UDP broadcast "who is JellyfinServer?" to port
    // 7359; each server answers with JSON {Address, Id, Name, EndpointAddress}
    // (jellyfin src/Jellyfin.Networking/AutoDiscoveryHost.cs:25,76 and
    // MediaBrowser.Model/ApiClient/ServerDiscoveryInfo.cs, commit 27d2979).
    void Shell::DiscoverServers()
    {
        if (m_loginSearching) return;
        m_loginSearching = true;
        DiscoveryData* d = new DiscoveryData;
        d->sent = 0;
        d->error = 0;
        const int gen = m_loginGen;
        m_tasks.Post(
            [d]()
            {
                SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
                if (s == INVALID_SOCKET) { d->error = WSAGetLastError(); return; }
                BOOL yes = TRUE;
                setsockopt(s, SOL_SOCKET, 0x5801, (const char*)&yes, sizeof(yes));   // plain UDP, as Log.cpp:148
                setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char*)&yes, sizeof(yes));   // winsockx.h:445
                DWORD timeout = 400;
                setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
                sockaddr_in to;
                ZeroMemory(&to, sizeof(to));
                to.sin_family = AF_INET;
                to.sin_port = htons(7359);
                to.sin_addr.s_addr = INADDR_BROADCAST;   // winsockx.h:364
                static const char ask[] = "who is JellyfinServer?";
                std::vector<std::string> ids;
                for (int round = 0; round < 3; ++round)
                {
                    if (sendto(s, ask, (int)strlen(ask), 0, (sockaddr*)&to, sizeof(to)) > 0) ++d->sent;
                    else d->error = WSAGetLastError();
                    const DWORD until = GetTickCount() + 900;
                    while ((int)(until - GetTickCount()) > 0)
                    {
                        char buf[1024];
                        sockaddr_in from;
                        int fromLen = sizeof(from);
                        const int n = recvfrom(s, buf, sizeof(buf) - 1, 0, (sockaddr*)&from, &fromLen);
                        if (n <= 0) continue;
                        buf[n] = 0;
                        Json::Value j;
                        std::string err;
                        if (!Json::Parse(std::string(buf, n), j, err)) continue;
                        const std::string id = j["Id"].Str(), address = j["Address"].Str();
                        if (address.empty()) continue;
                        bool seen = false;
                        for (size_t i = 0; i < ids.size(); ++i) if (ids[i] == id) seen = true;
                        if (seen) continue;
                        ids.push_back(id);
                        d->found.push_back(std::make_pair(j["Name"].WStr(), address));
                    }
                }
                closesocket(s);
            },
            [this, d, gen]()
            {
                m_loginSearching = false;
                Log::Write("LOGIN discovery sent=%d error=%d found=%u", d->sent, d->error, (unsigned)d->found.size());
                for (size_t i = 0; i < d->found.size(); ++i)
                    Log::Write("LOGIN found '%s' %s", Ascii(d->found[i].first).c_str(), d->found[i].second.c_str());
                if (gen == m_loginGen) m_loginFound = d->found;
                delete d;
            });
    }

    void Shell::CheckServer(const std::string& typed)
    {
        CheckData* c = new CheckData;
        c->urls = ServerCandidates(typed);
        if (c->urls.empty()) { delete c; return; }
        m_loginBusy = true;
        m_loginMsg = L"Connecting to " + Wide(c->urls.back()) + L"\x2026";
        const int gen = ++m_loginGen;
        const std::string device = m_host ? m_host->DeviceId() : std::string();
        m_tasks.Post(
            [c, device]()
            {
                for (size_t i = 0; i < c->urls.size(); ++i)
                {
                    std::string err;
                    if (JellyfinAuth::GetServerInfo(c->urls[i], device, 4000, c->info, err)) { c->ok = c->urls[i]; return; }
                    if (c->error.empty()) c->error = err;
                }
            },
            [this, c, gen]()
            {
                if (gen == m_loginGen)
                {
                    m_loginBusy = false;
                    if (!c->ok.empty())
                    {
                        m_loginServer = c->ok;
                        m_loginServerName = c->info.name;
                        m_loginServerVersion = c->info.version;
                        m_loginQc = c->info.quickConnect;
                        m_loginStep = 1;
                        m_loginFocus = m_loginUser.empty() ? 0 : 1;
                        m_loginMsg.clear();
                        Log::Write("LOGIN server ok %s '%s' quickconnect=%d", c->ok.c_str(),
                                   Ascii(c->info.name).c_str(), m_loginQc ? 1 : 0);
                    }
                    else
                    {
                        m_loginMsg = L"Couldn't connect to " + Wide(c->urls.back()) + L". " + Wide(c->error);
                        Log::Write("LOGIN server failed %s: %s", c->urls.back().c_str(), c->error.c_str());
                    }
                }
                delete c;
            });
    }

    void Shell::StartQuickConnect()
    {
        QcData* q = new QcData;
        q->ok = false;
        m_loginBusy = true;
        m_qcPolling = false;
        m_loginMsg = L"Getting a code\x2026";
        const int gen = ++m_loginGen;
        const std::string server = m_loginServer, device = m_host ? m_host->DeviceId() : std::string();
        m_tasks.Post([q, server, device]() { q->ok = JellyfinAuth::Start(server, device, q->qc, q->error); },
                     [this, q, gen]()
                     {
                         if (gen == m_loginGen)
                         {
                             m_loginBusy = false;
                             if (q->ok)
                             {
                                 m_qcCode = q->qc.code;
                                 m_qcSecret = q->qc.secret;
                                 m_qcPolling = true;
                                 m_qcPollTick = GetTickCount();
                                 m_loginStep = 2;
                                 m_loginMsg = L"Waiting for approval\x2026";
                                 Log::Write("LOGIN quick connect code ready");
                             }
                             else m_loginMsg = L"Quick Connect failed. " + Wide(q->error);
                         }
                         delete q;
                     });
    }

    void Shell::PollQuickConnect(DWORD now)
    {
        if (m_loginStep != 2 || !m_qcPolling || m_loginBusy || now - m_qcPollTick < 3000) return;
        m_qcPollTick = now;
        m_loginBusy = true;
        QcData* q = new QcData;
        q->ok = false;
        q->qc.code = m_qcCode;
        q->qc.secret = m_qcSecret;
        const int gen = m_loginGen;
        const std::string server = m_loginServer, device = m_host ? m_host->DeviceId() : std::string();
        m_tasks.Post(
            [q, server, device]()
            {
                q->state = JellyfinAuth::Poll(server, device, q->qc, q->error);
                if (q->state == JellyfinAuth::PIN_LINKED)
                    q->ok = JellyfinAuth::Finish(server, device, q->qc, q->session, q->error);
            },
            [this, q, gen]()
            {
                m_loginBusy = false;
                if (gen == m_loginGen && m_loginStep == 2)
                {
                    if (q->state == JellyfinAuth::PIN_FAILED)
                    {
                        m_qcPolling = false;
                        m_loginMsg = L"This code has expired. Press A for a new one.";
                        Log::Write("LOGIN quick connect expired: %s", q->error.c_str());
                    }
                    else if (q->state == JellyfinAuth::PIN_LINKED)
                    {
                        m_qcPolling = false;
                        std::string err = q->error;
                        Jellyfin::Client* api = NULL;
                        if (q->ok && m_host)
                            api = m_host->LoginToken(m_loginServer, q->session.token, q->session.userId,
                                                     q->session.username, err);
                        Log::Write("LOGIN quick connect approved, sign-in %s", api ? "ok" : "failed");
                        LoginDone(api, err);
                    }
                }
                delete q;
            });
    }

    void Shell::LoginDone(Jellyfin::Client* api, const std::string& error)
    {
        m_loginBusy = false;
        if (api)
        {
            m_loginPass.clear();
            m_homeError.clear();
            Connect(api, m_host);
            return;
        }
        m_loginMsg = L"Couldn't sign in. " + Wide(error);
    }

    // XShowKeyboardUI: xbox.h:2365; VKBD_* xam.h:467-494; completion with
    // XHasOverlappedIoCompleted / XGetOverlappedResult (xbox.h:966-976), as in
    // the SDK sample Source\Samples\Online\StringVerify\StringVerify.cpp.
    // One field per keyboard; a keyboard that is still closing refuses to
    // open (seen 2026-12-15), so a failed open is retried for 2 s.
    void Shell::ShowKeyboard(int field)
    {
        ZeroMemory(&m_kbOv, sizeof(m_kbOv));
        m_kbText[0] = 0;
        static std::wstring def;
        DWORD flags = VKBD_LATIN_FULL | VKBD_HIGHLIGHT_TEXT;
        const wchar_t* title = L"Jellyfin server";
        const wchar_t* desc = L"Enter the server address, for example 192.168.1.10:8096.";
        if (field == KB_SERVER) def = m_loginServer.empty() ? std::wstring(L"http://") : Wide(m_loginServer);
        else if (field == KB_USER)
        {
            def = m_loginUser;
            title = L"User name";
            desc = L"Enter your Jellyfin user name.";
        }
        else
        {
            def.clear();
            flags = VKBD_LATIN_PASSWORD;
            title = L"Password";
            desc = L"Enter the password for this Jellyfin user.";
        }
        const DWORD r = XShowKeyboardUI(XUSER_INDEX_ANY, flags, def.c_str(), title, desc, m_kbText,
                                        sizeof(m_kbText) / sizeof(m_kbText[0]), &m_kbOv);
        Log::Write("KEYBOARD field=%d -> %lu", field, (unsigned long)r);
        if (r == ERROR_IO_PENDING) { m_kb = field; m_kbPending = 0; return; }
        if (!m_kbPending) m_kbRetryUntil = GetTickCount() + 2000;
        if ((int)(m_kbRetryUntil - GetTickCount()) > 0) { m_kbPending = field; return; }
        m_kbPending = 0;
        m_loginMsg = L"The keyboard could not open (error " + Num((int)r) + L").";
    }

    void Shell::PollKeyboard()
    {
        if (!m_kb)
        {
            static DWORD s_last = 0;
            if (m_kbPending && GetTickCount() - s_last >= 250) { s_last = GetTickCount(); ShowKeyboard(m_kbPending); }
            return;
        }
        if (!XHasOverlappedIoCompleted(&m_kbOv)) return;
        const DWORD r = XGetOverlappedResult(&m_kbOv, NULL, FALSE);
        const int field = m_kb;
        m_kb = 0;
        Log::Write("KEYBOARD field=%d done -> %lu", field, (unsigned long)r);
        if (r != ERROR_SUCCESS) return;   // ERROR_CANCELLED: field unchanged
        const std::wstring text = m_kbText;
        ZeroMemory(m_kbText, sizeof(m_kbText));
        if (field == KB_SERVER)
        {
            const std::string s = Narrow(text);
            if (!s.empty() && s != "http://") CheckServer(s);
        }
        else if (field == KB_USER)
        {
            m_loginUser = text;
            if (!text.empty()) m_loginFocus = 1;
        }
        else
        {
            m_loginPass = text;
            m_loginFocus = 2;
        }
    }

    void Shell::LoginInput(WORD pressed, WORD rep, DWORD now)
    {
        if (m_loginAction == 1)
        {
            // Deferred one frame so "Signing in..." is on screen during the call.
            m_loginAction = 0;
            std::string err;
            Jellyfin::Client* api = m_host ? m_host->LoginPassword(m_loginServer, m_loginUser, m_loginPass, err) : NULL;
            Log::Write("LOGIN password user='%s' -> %s", Ascii(m_loginUser).c_str(), api ? "ok" : err.c_str());
            LoginDone(api, err);
            return;
        }
        const WORD keys = pressed | rep;
        int rows = 1;
        if (m_loginStep == 0) rows = 1 + (int)(m_loginFound.size() > 4 ? 4 : m_loginFound.size());
        else if (m_loginStep == 1) rows = 4;
        if ((keys & XINPUT_GAMEPAD_DPAD_DOWN) && m_loginFocus < rows - 1) ++m_loginFocus;
        if ((keys & XINPUT_GAMEPAD_DPAD_UP) && m_loginFocus > 0) --m_loginFocus;
        if (m_loginStep == 0)
        {
            if (pressed & XINPUT_GAMEPAD_Y) DiscoverServers();
            if ((pressed & XINPUT_GAMEPAD_A) && !m_loginBusy)
            {
                if (m_loginFocus == 0) ShowKeyboard(KB_SERVER);
                else CheckServer(m_loginFound[m_loginFocus - 1].second);
            }
            return;
        }
        if (m_loginStep == 1)
        {
            if (pressed & XINPUT_GAMEPAD_B) { m_loginStep = 0; m_loginFocus = 0; m_loginMsg.clear(); ++m_loginGen; return; }
            if (!(pressed & XINPUT_GAMEPAD_A) || m_loginBusy) return;
            if (m_loginFocus == 0) ShowKeyboard(KB_USER);
            else if (m_loginFocus == 1) ShowKeyboard(KB_PASS);
            else if (m_loginFocus == 2)
            {
                if (m_loginUser.empty()) { m_loginMsg = L"Enter your user name first."; return; }
                m_loginBusy = true;
                m_loginMsg = L"Signing in\x2026";
                m_loginAction = 1;
            }
            else if (m_loginQc) StartQuickConnect();
            return;
        }
        // Quick Connect code.
        if (pressed & XINPUT_GAMEPAD_B) { m_loginStep = 1; m_loginFocus = 3; m_qcPolling = false; ++m_loginGen; m_loginMsg.clear(); return; }
        if ((pressed & XINPUT_GAMEPAD_A) && !m_loginBusy) StartQuickConnect();
        (void)now;
    }

    void Shell::DrawLogin(DWORD now)
    {
        DrawBackdrop(std::string(), now);
        DrawTopRight(L"XenonFin", L"Sign In");
        m_fonts.Draw(m_loginStep == 2 ? L"Quick Connect" : L"Sign in to Jellyfin", 34, 26, 30, xf::Regular, kWhite,
                     420, kShadow);
        const float px = 40, py = 70, pw = 560, ph = 330;
        DrawPanel(px, py, pw, ph, 1);
        const float rx = px + 10, rw = pw - 20, rh = 40;
        if (m_loginStep == 0)
        {
            m_fonts.Draw(L"Choose your Jellyfin server", px + 18, py + 14, 20, xf::Medium, kWhite);
            float y = py + 50;
            const bool sel0 = m_loginFocus == 0;
            if (sel0) DrawSelection(rx, y, rw, rh);
            m_fonts.Draw(L"Server address", px + 22, y + 3, 13, xf::Regular, sel0 ? 0xFFE8F5D8 : kPanelText3);
            m_fonts.Draw(m_loginServer.empty() ? L"Press A to type an address" : Wide(m_loginServer).c_str(), px + 22,
                         y + 18, 17, xf::Medium, kWhite, rw - 30);
            y += rh + 14;
            gfx::Rect(px + 16, y - 7, pw - 32, 1, 0x30FFFFFF);
            m_fonts.Draw(L"Servers on your network", px + 22, y, 14, xf::Medium, kPanelText3);
            y += 22;
            const int n = (int)(m_loginFound.size() > 4 ? 4 : m_loginFound.size());
            for (int i = 0; i < n; ++i, y += rh + 2)
            {
                const bool sel = m_loginFocus == i + 1;
                if (sel) DrawSelection(rx, y, rw, rh);
                m_fonts.Draw(m_loginFound[i].first.c_str(), px + 22, y + 3, 17, xf::Medium, kWhite, rw - 30);
                m_fonts.Draw(Wide(m_loginFound[i].second).c_str(), px + 22, y + 22, 13, xf::Regular,
                             sel ? 0xFFE8F5D8 : kPanelText3, rw - 30);
            }
            if (!n)
                m_fonts.Draw(m_loginSearching ? L"Searching\x2026" : L"No servers found. Press Y to search again.",
                             px + 22, y + 4, 15, xf::Regular, kPanelText2);
            DrawLegend(true, false, true, L"Select", L"Search again");
        }
        else if (m_loginStep == 1)
        {
            std::wstring head = m_loginServerName.empty() ? std::wstring(L"Jellyfin") : m_loginServerName;
            m_fonts.Draw(head.c_str(), px + 18, py + 12, 20, xf::Medium, kWhite, pw - 36);
            const std::wstring sub = L"Jellyfin " + m_loginServerVersion + L"  \x2022  " + Wide(m_loginServer);
            m_fonts.Draw(sub.c_str(), px + 18, py + 38, 14, xf::Regular, kPanelText3, pw - 36);
            float y = py + 66;
            std::wstring dots;
            for (size_t i = 0; i < m_loginPass.size() && i < 24; ++i) dots += L'\x2022';
            struct R { const wchar_t* label; std::wstring value; bool dim; };
            R r[4] = { { L"User name", m_loginUser.empty() ? std::wstring(L"Press A to type") : m_loginUser, false },
                       { L"Password", m_loginPass.empty() ? std::wstring(L"Press A to type (leave empty if none)") : dots, false },
                       { L"", L"Sign In", false },
                       { L"", L"Use Quick Connect", !m_loginQc } };
            for (int i = 0; i < 4; ++i, y += rh + 6)
            {
                const bool sel = m_loginFocus == i;
                if (sel) DrawSelection(rx, y, rw, rh);
                if (i < 2)
                {
                    m_fonts.Draw(r[i].label, px + 22, y + 3, 13, xf::Regular, sel ? 0xFFE8F5D8 : kPanelText3);
                    m_fonts.Draw(r[i].value.c_str(), px + 22, y + 18, 17, xf::Medium, kWhite, rw - 30);
                }
                else
                {
                    m_fonts.Draw(r[i].value.c_str(), px + 22, y + 10, 18, xf::Medium, r[i].dim ? 0x80FFFFFF : kWhite);
                    if (i == 3)
                        m_fonts.Draw(m_loginQc ? L"Approve a code from another signed-in device"
                                               : L"Turned off on this server",
                                     px + 230, y + 13, 13, xf::Regular, sel ? 0xFFE8F5D8 : kPanelText3, rw - 220);
                }
            }
            DrawLegend(true, true, false, L"Select");
        }
        else
        {
            m_fonts.Draw(L"Enter this code in Jellyfin", px + 18, py + 14, 20, xf::Medium, kWhite);
            std::wstring code;
            for (size_t i = 0; i < m_qcCode.size(); ++i) { if (i) code += L' '; code += (wchar_t)m_qcCode[i]; }
            const float cw = m_fonts.Width(code.c_str(), 56, xf::Bold);
            m_fonts.Draw(code.c_str(), px + (pw - cw) * 0.5f, py + 62, 56, xf::Bold, kWhite);
            std::vector<std::wstring> lines;
            m_fonts.Wrap(L"On a phone or computer that is signed in to Jellyfin, open your user menu, choose "
                         L"Quick Connect and enter the code above.", 16, xf::Regular, pw - 60, lines);
            for (size_t i = 0; i < lines.size(); ++i)
                m_fonts.Draw(lines[i].c_str(), px + 30, py + 150 + i * 22.0f, 16, xf::Regular, kPanelText2);
            DrawLegend(true, true, false, L"New code");
        }
        if (!m_loginMsg.empty())
        {
            std::vector<std::wstring> lines;
            m_fonts.Wrap(m_loginMsg.c_str(), 15, xf::Regular, pw - 40, lines, 2);
            for (size_t i = 0; i < lines.size(); ++i)
                m_fonts.Draw(lines[i].c_str(), px + 20, py + ph - 46 + i * 19.0f, 15, xf::Medium, 0xFFFFE08A, pw - 40);
        }
        DrawSphere(now);
    }
}
