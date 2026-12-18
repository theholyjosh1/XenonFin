// xenonfin_app.cpp - XenonFin's own app/UI on top of jellyfin360's proven
// playback engine (A2). The engine's thread/audio/network core is unchanged.
// 640x480 backbuffer; our 5x7 font and SafeRect math; our portable Jellyfin
// client. No jellyfin360 UI/screens are used.
#include <xtl.h>
#include <stdio.h>
#include <string>
#include <vector>

#include "App.h"
#include "Draw.h"
#include "FFPlayer.h"
#include "Guard.h"
#include "Http.h"
#include "Json.h"
#include "Log.h"
#include "api/config_text.h"
#include "api/jellyfin.h"
#include "api/net_address.h"
#include "api/phase3_stream.h"
#include "JellyfinApi.h"
#include "JellyfinAuth.h"
#include "../src/Config.h"   // jellyfin360 AuthStore (a bare Config.h finds FFmpeg's)
#include "platform/xbox/net_http.h"
#include "ui/font5x7.h"
#include "ui/safe_rect.h"
#include "ui_renderer.h"
#include "image_cache.h"
#include "theme.h"
#include "screenshot.h"
#ifndef XF_NOUI
#include "gfx.h"
#include "nxe_ui.h"
#endif

namespace
{
    bool g_noPrompt = false;   // NXE shell already chose resume / start over
    struct FrameProf
    {
        DWORD start, total, oldImg, pump, input, draw, present;
        FrameProf() : start(0), total(0), oldImg(0), pump(0), input(0), draw(0), present(0) {}
    };
    FrameProf g_prof, g_profWorst;
    DWORD g_profLogTick = 0;
    struct PlatformTransport : public jellyfin::HttpTransport
    {
        bool Perform(const http::Request& request, http::Response& response,
                     char* error, int errorSize)
        {
            return net_http::Perform(request, response, error, errorSize, 10000);
        }
    };

    std::string g_autoplay;
    DWORD g_autoStopMs = 0;
    bool g_overlay = true;
    int g_selection = 0;
    bool g_inPlayback = false;
    int g_itemSelection = 0;
    int g_listTop = 0;        // first entry drawn in the text-only item list
    bool g_browsingItems = false;
    int g_videoKbps = 2000, g_maxWidth = 640, g_maxHeight = 480, g_playSeconds = 0;
    bool g_resumePrompt = false, g_autoResume = false;
    bool g_settings = false;
    int g_settingSelection = 2;
    const int kPresetKbps[4] = { 1500, 3000, 6000, 4000 };
    const int kPresetHeight[4] = { 480, 480, 480, 720 };
    const char* const kPresetName[4] = { "LOW 1.5M 480p", "MED 3M 480p",
                                         "HIGH 6M 480p", "720p 4M" };
    std::string g_pendingItem;
    bool g_wasActive = false;
    DWORD g_lastSeekTick = 0;
    int g_seekTest = 0;
    bool g_seekRestart = false;
    // Player-only controls: hide every text element, and cycle the three
    // widescreen display modes without changing the 4:3 framebuffer.
    bool g_playerText = true;
    int g_displayMode = 0;   // 0 letterbox, 1 stretch, 2 zoom
int g_subtitles = 1;      // 0 off (SUBS_OFF), 1 server default (Options > Audio)
DWORD g_padSeen[16];      // last XInputGetState press per button bit
DWORD g_remoteSent[16];   // last remote key turned into that bit
int g_playAudio = -1;     // tracks chosen on the details screen for this item (-1 = default)
int g_playSubs = -1;      // -1 = Options setting, -2 = off, else MediaStream index
int g_safe[4] = { 0, 0, 0, 0 };   // screen edges L T R B (xenonfin.ini left/top/right/bottom)
int g_liveTvRow = 0, g_musicRow = 0;   // Library Options (xenonfin.ini live_tv / music), off by default
bool g_live = false;      // playing a Live TV channel: no pause, no seeking
bool g_music = false;     // playing a song (audio-only stream, Now Playing screen)
int g_testRemote = -1;    // TEST ONLY (autorun): dashboard Pause/Unpause/Stop sent to ourselves
DWORD g_testRemoteTick = 0;
    int g_appliedMode = -1;
    double g_testDar = 0.0;   // test-only override for widescreen-mode verification
    bool g_autorun = false;   // only unattended harness runs may exit to dashboard
    bool g_resumeMode = false, g_fromResume = false;
    jellyfin::Items g_resumeItems;
    int g_bitrateRetries = 0;
    // Stream URL form. 0 = server TranscodingUrl + 640x480 cap (proven on
    // 2026-11-29). If the server rejects it, ProbeStreams() tries the other
    // forms once per item and keeps the first that delivers bytes.
    int g_urlVariant = 0;
    std::string g_probedItem;
    long g_seen401 = 0;   // Http::UnauthorizedCount() already handled
    double g_lastPlayFrom = 0.0;
    int g_seekMode = 1;        // 1 = server StartTimeTicks + timeOffset, 0 = fast-forward
    DWORD g_openTick = 0;      // for the seek/start latency log
    int g_pendingSeek = 0;     // accumulated D-pad seek, seconds
    DWORD g_pendingSeekTick = 0;
    // Server reporting. "Started" is sent only once a frame is on screen and
    // "Stopped" only for a session that started, so a failed start never
    // overwrites the user's resume point with 0 (it did before 2026-12-15).
    bool g_startReported = false;   // per user playback (survives seek restarts)
    bool g_shownSinceOpen = false;  // per stream open: first frame reached
    static const char* const kVariantNames[6] = {
        "server+cap", "server", "manual-mkv", "manual-mp4", "static", "hls" };
    // Log a URL without its access token.
    std::string RedactUrl(const std::string& url)
    {
        std::string out = url;
        const char* const keys[2] = { "api_key=", "ApiKey=" };
        for (int k = 0; k < 2; ++k)
        {
            size_t p = 0;
            while ((p = out.find(keys[k], p)) != std::string::npos)
            {
                p += strlen(keys[k]);
                size_t e = out.find('&', p);
                out.replace(p, (e == std::string::npos ? out.size() : e) - p, "REDACTED");
            }
        }
        return out;
    }
    // The 5x7 font is ASCII only. Fold UTF-8 from the server: Latin-1 letters
    // to their base letter, typographic quotes/dashes/ellipsis to ASCII,
    // anything else to '?' (one per code point, not per byte).
    std::string AsciiFold(const char* in)
    {
        static const char kLatin1[] =   // U+00C0..U+00FF
            "AAAAAAACEEEEIIII" "DNOOOOOxOUUUUYTs"
            "aaaaaaaceeeeiiii" "dnooooo/ouuuuyty";
        std::string out;
        const unsigned char* p = (const unsigned char*)in;
        while (*p)
        {
            unsigned int cp = *p, extra = 0;
            if (cp < 0x80) { out += (char)cp; ++p; continue; }
            if ((cp & 0xE0) == 0xC0) { cp &= 0x1F; extra = 1; }
            else if ((cp & 0xF0) == 0xE0) { cp &= 0x0F; extra = 2; }
            else if ((cp & 0xF8) == 0xF0) { cp &= 0x07; extra = 3; }
            else { out += '?'; ++p; continue; }
            ++p;
            for (unsigned int k = 0; k < extra && (*p & 0xC0) == 0x80; ++k, ++p)
                cp = (cp << 6) | (*p & 0x3F);
            if (cp >= 0xC0 && cp <= 0xFF) out += kLatin1[cp - 0xC0];
            else if (cp == 0x2018 || cp == 0x2019) out += '\'';
            else if (cp == 0x201C || cp == 0x201D) out += '"';
            else if (cp == 0x2013 || cp == 0x2014) out += '-';
            else if (cp == 0x2026) out += "...";
            else if (cp == 0xA0) out += ' ';
            else out += '?';
        }
        return out;
    }

    // "Series - S1 E2 - Title" for episodes (series only in mixed lists such
    // as Continue Watching), plain name otherwise.
    std::string EntryText(const jellyfin::Items& list, int i, bool withSeries)
    {
        std::string text;
        if (_stricmp(list.types[i], "Episode") == 0)
        {
            if (withSeries && list.series[i][0] != '\0')
                text = AsciiFold(list.series[i]) + " - ";
            char num[24] = "";
            if (list.season[i] >= 0 && list.episode[i] >= 0)
                _snprintf(num, sizeof(num) - 1, "S%d E%d - ", list.season[i], list.episode[i]);
            else if (list.episode[i] >= 0)
                _snprintf(num, sizeof(num) - 1, "E%d - ", list.episode[i]);
            num[sizeof(num) - 1] = '\0';
            text += num;
        }
        return text + AsciiFold(list.names[i]);
    }

    // Word wrap: first line `width` chars, continuation lines 2 fewer
    // (they are indented). Words longer than a line are split.
    void WrapText(const std::string& text, int width, std::vector<std::string>& lines)
    {
        lines.clear();
        size_t pos = 0;
        while (pos < text.size())
        {
            const size_t w = (size_t)(lines.empty() ? width : width - 2);
            while (pos < text.size() && text[pos] == ' ') ++pos;
            if (pos >= text.size()) break;
            if (text.size() - pos <= w) { lines.push_back(text.substr(pos)); break; }
            size_t cut = text.rfind(' ', pos + w);
            if (cut == std::string::npos || cut <= pos) cut = pos + w;
            lines.push_back(text.substr(pos, cut - pos));
            pos = cut;
        }
        if (lines.empty()) lines.push_back(std::string());
    }

    static const char* const kDisplayNames[3] = { "LETTERBOX", "STRETCH", "ZOOM" };
    // P0 renderer switches (game:\xenonfin.ini). Safe mode uses solid quads
    // and the proven 5x7 font only.
    bool g_uiTextures = true, g_uiText = true, g_uiImages = true;
    bool uiGloss = true, uiRipple = true, g_safeMode = true, g_shotSwap = false;
    int g_testPattern = 0;
    std::string g_pendingShot;

    void ReadExtraIni()
    {
        HANDLE f = CreateFileA("game:\\jellyfin.ini", GENERIC_READ,
                               FILE_SHARE_READ, NULL, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) return;
        char text[8192];
        DWORD read = 0;
        memset(text, 0, sizeof(text));
        if (ReadFile(f, text, sizeof(text) - 1, &read, NULL))
        {
            text[read] = '\0';
            char line[512];
            char* p = text;
            while (*p != '\0')
            {
                char* end = p;
                while (*end != '\0' && *end != '\r' && *end != '\n') ++end;
                size_t n = (size_t)(end - p);
                if (n < sizeof(line))
                {
                    memcpy(line, p, n); line[n] = '\0';
                    if (_strnicmp(line, "autoplay=", 9) == 0)
                        g_autoplay = line + 9;
                    else if (_strnicmp(line, "autostop_ms=", 12) == 0)
                        g_autoStopMs = (DWORD)atoi(line + 12);
                }
                p = end;
                while (*p == '\r' || *p == '\n') ++p;
            }
        }
        CloseHandle(f);
    }

    static bool ReadIntIni(const char* file, const char* key, int& value)
    {
        HANDLE f = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) return false;
        char text[8192];
        DWORD read = 0;
        memset(text, 0, sizeof(text));
        if (ReadFile(f, text, sizeof(text) - 1, &read, NULL)) text[read] = '\0';
        CloseHandle(f);
        char* p = text;
        while (*p != '\0')
        {
            char* end = p;
            while (*end != '\0' && *end != '\r' && *end != '\n') ++end;
            char line[512];
            const size_t n = (size_t)(end - p);
            if (n < sizeof(line))
            {
                memcpy(line, p, n); line[n] = '\0';
                const size_t keylen = strlen(key);
                if (_strnicmp(line, key, keylen) == 0 && line[keylen] == '=')
                    value = atoi(line + keylen + 1);
            }
            p = end;
            while (*p == '\r' || *p == '\n') ++p;
        }
        return true;
    }

    // Rewrites key=value lines in an ini (appending missing keys); every
    // other line is kept. Same file APIs as SaveQualityPreset.
    static bool WriteIniStrings(const char* file, const char* const* keys, const std::string* values, int n);
    static bool WriteIniValues(const char* file, const char* const* keys, const int* values, int n)
    {
        std::vector<std::string> s(n);
        for (int k = 0; k < n; ++k)
        {
            char b[24];
            _snprintf(b, sizeof(b) - 1, "%d", values[k]);
            b[sizeof(b) - 1] = 0;
            s[k] = b;
        }
        return WriteIniStrings(file, keys, &s[0], n);
    }

    static bool WriteIniStrings(const char* file, const char* const* keys, const std::string* values, int n)
    {
        char text[8192];
        DWORD read = 0;
        text[0] = '\0';
        HANDLE f = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE)
        {
            ReadFile(f, text, sizeof(text) - 1, &read, NULL);
            CloseHandle(f);
            text[read] = '\0';
        }
        std::string out;
        std::vector<bool> written(n, false);
        for (char* p = text; *p != '\0'; )
        {
            char* end = p;
            while (*end != '\0' && *end != '\r' && *end != '\n') ++end;
            std::string line(p, end);
            for (int k = 0; k < n; ++k)
            {
                const size_t len = strlen(keys[k]);
                if (line.size() > len && _strnicmp(line.c_str(), keys[k], len) == 0 && line[len] == '=')
                {
                    line = std::string(keys[k]) + "=" + values[k];
                    written[k] = true;
                }
            }
            out += line + "\r\n";
            p = end;
            while (*p == '\r' || *p == '\n') ++p;
        }
        for (int k = 0; k < n; ++k)
        {
            if (written[k]) continue;
            out += std::string(keys[k]) + "=" + values[k] + "\r\n";
        }
        f = CreateFileA(file, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) return false;
        DWORD done = 0;
        const BOOL ok = WriteFile(f, out.c_str(), (DWORD)out.size(), &done, NULL);
        FlushFileBuffers(f);
        CloseHandle(f);
        return ok && done == out.size();
    }

    static bool ReadStrIni(const char* file, const char* key, std::string& value)
    {
        HANDLE f = CreateFileA(file, GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) return false;
        char text[8192];
        DWORD read = 0;
        memset(text, 0, sizeof(text));
        if (ReadFile(f, text, sizeof(text) - 1, &read, NULL)) text[read] = '\0';
        CloseHandle(f);
        const size_t keylen = strlen(key);
        bool found = false;
        for (char* p = text; *p != '\0'; )
        {
            char* end = p;
            while (*end != '\0' && *end != '\r' && *end != '\n') ++end;
            if ((size_t)(end - p) > keylen && _strnicmp(p, key, keylen) == 0 &&
                p[keylen] == '=')
            {
                value.assign(p + keylen + 1, end);
                found = true;
            }
            p = end;
            while (*p == '\r' || *p == '\n') ++p;
        }
        return found;
    }

    // A0: unattended INPUT SCRIPT runner. game:\xf_script.txt is TEST ONLY.
    // Lines: WAIT <ms> | PRESS <A,B,X,Y,UP,DOWN,LEFT,RIGHT,...> |
    //        HOLD <buttons> <ms> | END | ; comment
    // Steps are fed into the same Update() input path as real pad input, so
    // scripts exercise exactly the code a user does. Every step is logged.
    struct InputScript
    {
        enum { MAX_STEPS = 256, MAX_LINE = 160 };
        enum Type { T_WAIT, T_PRESS, T_HOLD };
        struct Step
        {
            Type type;
            WORD buttons;
            DWORD ms;
            int pattern;
            char shot[64];
            bool fired;
            char text[96];
        };
        Step steps[MAX_STEPS];
        int count, index;
        DWORD started;
        bool active, done;
        WORD pressed, held;

        InputScript() : count(0), index(0), started(0), active(false),
                        done(false), pressed(0), held(0) {}

        static WORD ButtonBit(const char* n)
        {
            if (_stricmp(n, "A") == 0) return XINPUT_GAMEPAD_A;
            if (_stricmp(n, "B") == 0) return XINPUT_GAMEPAD_B;
            if (_stricmp(n, "X") == 0) return XINPUT_GAMEPAD_X;
            if (_stricmp(n, "Y") == 0) return XINPUT_GAMEPAD_Y;
            if (_stricmp(n, "UP") == 0) return XINPUT_GAMEPAD_DPAD_UP;
            if (_stricmp(n, "DOWN") == 0) return XINPUT_GAMEPAD_DPAD_DOWN;
            if (_stricmp(n, "LEFT") == 0) return XINPUT_GAMEPAD_DPAD_LEFT;
            if (_stricmp(n, "RIGHT") == 0) return XINPUT_GAMEPAD_DPAD_RIGHT;
            if (_stricmp(n, "LB") == 0) return XINPUT_GAMEPAD_LEFT_SHOULDER;
            if (_stricmp(n, "RB") == 0) return XINPUT_GAMEPAD_RIGHT_SHOULDER;
            if (_stricmp(n, "BACK") == 0) return XINPUT_GAMEPAD_BACK;
            if (_stricmp(n, "START") == 0) return XINPUT_GAMEPAD_START;
            return 0;
        }
        static WORD ParseButtons(const char* s)
        {
            WORD b = 0;
            const char* p = s;
            while (*p != '\0')
            {
                while (*p == ' ' || *p == '\t' || *p == ',') ++p;
                const char* e = p;
                while (*e != '\0' && *e != ' ' && *e != '\t' && *e != ',') ++e;
                if (e > p)
                {
                    char name[32];
                    const size_t n = (size_t)(e - p);
                    memcpy(name, p, n < sizeof(name) - 1 ? n : sizeof(name) - 1);
                    name[n < sizeof(name) - 1 ? n : sizeof(name) - 1] = '\0';
                    b |= ButtonBit(name);
                }
                p = e;
            }
            return b;
        }
        void Load()
        {
            HANDLE f = CreateFileA("game:\\xf_script.txt", GENERIC_READ,
                                   FILE_SHARE_READ, NULL, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, NULL);
            if (f == INVALID_HANDLE_VALUE) return;
            char text[16384];
            DWORD read = 0;
            memset(text, 0, sizeof(text));
            if (ReadFile(f, text, sizeof(text) - 1, &read, NULL)) text[read] = '\0';
            CloseHandle(f);
            char* p = text;
            while (*p != '\0' && count < MAX_STEPS)
            {
                char* end = p;
                while (*end != '\0' && *end != '\r' && *end != '\n') ++end;
                char line[MAX_LINE];
                const size_t n = (size_t)(end - p);
                memcpy(line, p, n < sizeof(line) - 1 ? n : sizeof(line) - 1);
                line[n < sizeof(line) - 1 ? n : sizeof(line) - 1] = '\0';
                p = end;
                while (*p == '\r' || *p == '\n') ++p;
                char* t = line;
                while (*t == ' ' || *t == '\t') ++t;
                if (*t == '\0' || *t == ';' || *t == '#') continue;
                char cmd[32] = "";
                char args[MAX_LINE] = "";
                char* split = t;
                while (*split != '\0' && *split != ' ' && *split != '\t') ++split;
                const size_t cmdLen = (size_t)(split - t);
                memcpy(cmd, t, cmdLen < sizeof(cmd) - 1 ? cmdLen : sizeof(cmd) - 1);
                cmd[cmdLen < sizeof(cmd) - 1 ? cmdLen : sizeof(cmd) - 1] = '\0';
                while (*split == ' ' || *split == '\t') ++split;
                strncpy_s(args, sizeof(args) - 1, split, _TRUNCATE);
                if (cmd[0] == '\0') continue;
                if (_stricmp(cmd, "END") == 0) break;
                Step s;
                s.type = T_WAIT;
                s.buttons = 0;
                s.ms = 500;
                s.pattern = 0;
                s.shot[0] = '\0';
                s.fired = false;
                strncpy_s(s.text, sizeof(s.text) - 1, t, _TRUNCATE);
                if (_stricmp(cmd, "WAIT") == 0)
                    s.ms = (DWORD)atoi(args);
                else if (_stricmp(cmd, "PATTERN") == 0)
                {
                    s.ms = 400;
                    s.pattern = atoi(args);
                }
                else if (_stricmp(cmd, "SHOT") == 0)
                {
                    s.ms = 600;
                    strncpy_s(s.shot, sizeof(s.shot) - 1, args, _TRUNCATE);
                }
                else if (_stricmp(cmd, "PRESS") == 0 ||
                         _stricmp(cmd, "HOLD") == 0)
                {
                    s.type = _stricmp(cmd, "HOLD") == 0 ? T_HOLD : T_PRESS;
                    s.buttons = ParseButtons(args);
                    char* sp = strchr(args, ' ');
                    s.ms = s.type == T_HOLD
                           ? (sp ? (DWORD)atoi(sp + 1) : 500)
                           : 160;
                }
                else continue;
                steps[count++] = s;
            }
            if (count > 0)
            {
                active = true;
                index = 0;
                started = GetTickCount();
                Log::Write("SCRIPT LOADED %d steps", count);
            }
        }
        void Tick()
        {
            pressed = held = 0;
            if (!active) return;
            const DWORD now = GetTickCount();
            while (index < count && (DWORD)(now - started) >= steps[index].ms)
            {
                steps[index].fired = false;
                started += steps[index].ms;
                const int n = ++index;
                Log::Write("SCRIPT STEP %d %s", n, steps[n - 1].text);
                if (steps[n - 1].pattern > 0) g_testPattern = steps[n - 1].pattern;
                if (steps[n - 1].shot[0] != '\0') g_pendingShot = steps[n - 1].shot;
            }
            if (index >= count)
            {
                if (!done)
                {
                    done = true;
                    active = false;
                    Log::Write("SCRIPT DONE");
                }
                return;
            }
            const Step& s = steps[index];
            if (s.type != T_WAIT)
            {
                if (!s.fired)
                {
                    pressed = s.buttons;
                    const_cast<Step&>(s).fired = true;
                    Log::Write("SCRIPT FIRE %s buttons=%04X", s.text, pressed);
                }
                if (s.type == T_HOLD) held = s.buttons;
            }
        }
    };
    static InputScript g_script;

    void DrawChar(char c, float x, float y, float scale, DWORD color)
    {
        const unsigned char* glyph = ui::Glyph(c);
        for (int row = 0; row < 7; ++row)
        {
            const unsigned char bits = glyph[row];
            for (int col = 0; col < 5; ++col)
            {
                if (bits & (1 << (4 - col)))
                    Draw::Rect(x + col * scale, y + row * scale,
                               x + (col + 1) * scale, y + (row + 1) * scale,
                               color);
            }
        }
    }

    void DrawText(const char* text, float x, float y, float scale, DWORD color)
    {
        for (const char* p = text; *p != '\0'; ++p)
        {
            if (*p == '\n') { y += 9 * scale; x = 0; continue; }
            DrawChar(*p, x, y, scale, color);
            x += 6 * scale;
        }
    }

    std::string Narrow(const std::wstring& s)
    {
        std::string out;
        for (size_t i = 0; i < s.size(); ++i)
            out.push_back(s[i] < 128 ? (char)s[i] : '?');
        return out;
    }
}

class XenonFinApp : public App
#ifndef XF_NOUI
                  , public nxe::Host
#endif
{
public:
    XenonFinApp() : m_player(), m_browser(NULL), m_api(NULL), m_status("Starting"),
                    m_uiScale(1.0f), m_uiX(0.0f), m_uiY(0.0f), m_real4by3(false) {}
    ~XenonFinApp() { delete m_api; delete m_browser; }

protected:
    virtual HRESULT Initialize()
    {
        // main() requests 640x480 before CreateDevice; query the ACTUAL
        // backbuffer here and draw with that. A 720p fallback still works.
        int screenW = 640, screenH = 480;
        IDirect3DSurface9* backBuffer = NULL;
        if (SUCCEEDED(m_pd3dDevice->GetRenderTarget(0, &backBuffer)) &&
            backBuffer != NULL)
        {
            D3DSURFACE_DESC desc;
            ZeroMemory(&desc, sizeof(desc));
            backBuffer->GetDesc(&desc);
            if (desc.Width > 0 && desc.Height > 0)
            {
                screenW = (int)desc.Width;
                screenH = (int)desc.Height;
            }
            backBuffer->Release();
        }
        const bool real4by3 = ((float)screenW / (float)screenH) < 1.5f;
        const int contentH = screenH;
        const int contentW = real4by3 ? screenW : (int)(screenH * 4.0f / 3.0f + 0.5f);
        m_content.x1 = (screenW - contentW) / 2;
        m_content.y1 = 0;
        m_content.x2 = m_content.x1 + contentW;
        m_content.y2 = contentH;
        m_uiScale = (float)contentW / 640.0f;
        m_uiX = (float)m_content.x1;
        m_uiY = 0.0f;
        Log::Write("CONTENT %d,%d %dx%d in %dx%d uiScale=%.2f",
                   m_content.x1, m_content.y1, contentW, contentH,
                   screenW, screenH, m_uiScale);
        if (!Draw::Startup(m_pd3dDevice, screenW, screenH))
        {
            Log::Write("Draw::Startup failed");
            return E_FAIL;
        }
        // Foundation NXE renderer; falls back to the 5x7 font if the baked
        // glyph atlases are missing.
#ifdef XF_NOUI
        Log::Write("NOUI build: text interface only");
#else
        if (!m_ui.Startup(m_pd3dDevice, screenW, screenH))
            Log::Write("UI renderer incomplete - using fallback text");
        // NXE shell (U1-U7). font_family=lato (OFL, default, shareable) or
        // convection (private Microsoft font; opt in via xenonfin.ini).
        if (gfx::Startup(m_pd3dDevice, screenW, screenH))
        {
            gfx::SetTransform(m_uiX, m_uiY, m_uiScale);
            std::string family = "lato";
            ReadStrIni("game:\\xenonfin.ini", "font_family", family);
            const bool lato = _stricmp(family.c_str(), "lato") == 0;
            m_shell.Startup(lato ? "game:\\lato.xfp" : "game:\\convection.xfp",
                            lato ? NULL : "game:\\lato.xfp");
        }
#endif
        // This calls fg_init() -> avcodec_register_all() + av_register_all().
        // A previous splice accidentally dropped this call, which made the
        // linker strip every demuxer (/OPT:REF) and left no input formats.
        if (!m_player.Startup(m_pd3dDevice))
        {
            Log::Write("FFPlayer::Startup failed");
            return E_FAIL;
        }
        m_real4by3 = real4by3;
        m_player.SetTvAspect(m_real4by3 ? 4.0f / 3.0f : 16.0f / 9.0f);
        m_player.SetAspect(FFPlayer::ASPECT_4_3);
        void XfEvidence();
        XfEvidence();
        ReadExtraIni();
        g_script.Load();
        ReadIntIni("game:\\xenonfin.ini", "video_bitrate", g_videoKbps);
        ReadIntIni("game:\\xenonfin.ini", "max_width", g_maxWidth);
        ReadIntIni("game:\\xenonfin.ini", "max_height", g_maxHeight);
        ReadIntIni("game:\\xenonfin.ini", "play_seconds", g_playSeconds);
        ReadIntIni("game:\\xenonfin.ini", "seek_test", g_seekTest);
        ReadIntIni("game:\\xenonfin.ini", "seek_mode", g_seekMode);
        int v = 1;
        ReadIntIni("game:\\xenonfin.ini", "ui_textures", v); g_uiTextures = v != 0;
        v = 1; ReadIntIni("game:\\xenonfin.ini", "ui_text", v); g_uiText = v != 0;
        v = 1; ReadIntIni("game:\\xenonfin.ini", "ui_images", v); g_uiImages = v != 0;
        v = 1; ReadIntIni("game:\\xenonfin.ini", "ui_gloss", v); uiGloss = v != 0;
        v = 1; ReadIntIni("game:\\xenonfin.ini", "ui_ripple", v); uiRipple = v != 0;
        v = 1; ReadIntIni("game:\\xenonfin.ini", "safe_mode", v); g_safeMode = v != 0;
        v = 0; ReadIntIni("game:\\xenonfin.ini", "shot_swap", v); g_shotSwap = v != 0;
#ifdef XF_NOUI
        g_playerText = false;   // NOUI build: no text on the player by default
        v = 0;
#else
        v = 0;   // the NXE playback bar replaces the debug text (X shows it)
#endif
        ReadIntIni("game:\\xenonfin.ini", "player_text", v);
        g_playerText = v != 0;
        v = 0; ReadIntIni("game:\\xenonfin.ini", "display_mode", g_displayMode);
        ReadIntIni("game:\\xenonfin.ini", "subtitles", g_subtitles);
        // Screen edges, same keys as the Phase 1.2 calibration (settings_text.cpp).
        ReadIntIni("game:\\xenonfin.ini", "left", g_safe[0]);
        ReadIntIni("game:\\xenonfin.ini", "top", g_safe[1]);
        ReadIntIni("game:\\xenonfin.ini", "right", g_safe[2]);
        ReadIntIni("game:\\xenonfin.ini", "bottom", g_safe[3]);
        ReadIntIni("game:\\xenonfin.ini", "live_tv", g_liveTvRow);
        ReadIntIni("game:\\xenonfin.ini", "music", g_musicRow);
        v = 0; ReadIntIni("game:\\xenonfin.ini", "autorun", v); g_autorun = v != 0;
        v = 0; ReadIntIni("game:\\xenonfin.ini", "test_remote", v); g_testRemote = g_autorun && v ? 0 : -1;
        if (g_displayMode < 0 || g_displayMode > 2) g_displayMode = 0;
        char darText[32] = "";
        // ReadIntIni returns true when the FILE exists, so v must be reset
        // (it used to carry autorun's value into the test DAR override).
        v = 0;
        if (ReadIntIni("game:\\xenonfin.ini", "test_dar_x100", v) && v > 0)
            g_testDar = v / 100.0;
        Log::Write("PLAYER TEXT visible=%d display=%s", g_playerText ? 1 : 0,
                   kDisplayNames[g_displayMode]);
        ReadIntIni("game:\\xenonfin.ini", "test_pattern", g_testPattern);
#ifndef XF_NOUI
        if (m_shell.Ready())
        {
            nxe::Settings s;
            s.quality = 2;
            for (int i = 0; i < 4; ++i)
                if (kPresetKbps[i] == g_videoKbps && kPresetHeight[i] == g_maxHeight) s.quality = i;
            g_settingSelection = s.quality;
            s.display = g_displayMode;
            s.stats = g_playerText ? 1 : 0;
            s.subtitles = g_subtitles ? 1 : 0;
            for (int i = 0; i < 4; ++i) s.safe[i] = g_safe[i];
            s.liveTv = g_liveTvRow ? 1 : 0;
            s.music = g_musicRow ? 1 : 0;
            m_shell.SetScreen(m_uiX, m_uiY, m_uiScale);
            m_shell.SetSettings(s);
        }
#endif
        // Hold LB+RB at launch to force readable safe mode.
        if ((ReadPads()->wButtons &
             (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) ==
            (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))
            g_safeMode = true;
        if (g_safeMode)
            g_uiTextures = g_uiImages = uiGloss = uiRipple = false;
        m_ui.SetFeatures(g_uiTextures, g_uiText, g_uiImages, uiGloss, uiRipple);
        Log::Write("UI FLAGS textures=%d text=%d images=%d gloss=%d ripple=%d safe=%d pattern=%d",
                   g_uiTextures, g_uiText, g_uiImages, uiGloss, uiRipple,
                   g_safeMode, g_testPattern);
        int autoResume = 0;
        ReadIntIni("game:\\xenonfin.ini", "auto_resume", autoResume);
        g_autoResume = autoResume != 0;
        Log::Write("STREAM SETTINGS %dx%d %d kbps play_seconds=%d", g_maxWidth,
                   g_maxHeight, g_videoKbps, g_playSeconds);
        // Autoplay is only for unattended tests; normal launches show menus.
        // Performed after login/m_api creation (see below).
        // autostop_ms is a TEST-ONLY watchdog left in jellyfin.ini by the
        // harness. Never let it dump a real user to the dashboard: it applies
        // only when this launch is an unattended autorun (autoplay + resume).
        if (g_autorun && g_autoStopMs > 0 && g_autoResume && !g_autoplay.empty())
        {
            Guard_ExitAfter(g_autoStopMs);
            Log::Write("Unattended autostop after %lu ms", g_autoStopMs);
        }
        char detail[128] = "";
        if (!net_http::Startup(detail, sizeof(detail)))
        { m_status = "NET START FAILED"; Log::Write("net_http::Startup: %s", detail); return S_OK; }
        if (!net_http::CheckReady(detail, sizeof(detail)))
        { m_status = "NET NOT READY"; Log::Write("net_http::CheckReady: %s", detail); return S_OK; }

        // Sign in: the account in jellyfin.ini, else the token a login-page
        // sign-in saved in auth.ini; else (UI build) the login page (U9).
        m_browser = new jellyfin::Client();
        m_browser->transport = new PlatformTransport();
        const char* code = "";
        std::string reason;
        bool forceLogin = false;
#ifndef XF_NOUI
        {
            // TEST ONLY: show the login page even with a working sign-in.
            int force = 0;
            ReadIntIni("game:\\xenonfin.ini", "test_force_login", force);
            forceLogin = g_autorun && force != 0;
            if (forceLogin) Log::Write("TEST force_login: login page");
        }
#endif
        const bool fromIni = !forceLogin && SignInFromIni(code, reason);
        const bool signedIn = fromIni || (!forceLogin && SignInFromToken(code, reason));
        if (!signedIn)
        {
            Log::Write("SIGN IN needed: %s (%s)", code, reason.c_str());
#ifndef XF_NOUI
            if (m_shell.Ready())
            {
                m_status = "LOGIN";
                m_shell.StartLogin(this, m_serverUrl, reason);
                return S_OK;
            }
#endif
            m_status = code;
            return S_OK;
        }
        if (fromIni && !m_browser->FetchLibraries())
        { m_status = "LIBRARIES FAILED"; return S_OK; }
        jellyfin::Config& config = m_browser->config;
        if (fromIni)
        {
            char baseUrl[256];
            _snprintf(baseUrl, sizeof(baseUrl) - 1, "http://%s:%d%s", config.host,
                      config.port, config.basePath);
            baseUrl[sizeof(baseUrl) - 1] = '\0';
            m_api = new Jellyfin::Client(baseUrl, m_browser->session.accessToken,
                                         jellyfin::DeviceId(), m_browser->session.userId);
        }
        m_status = "READY";
        Log::Write("XenonFin UI ready: %d libraries, user=%s",
                   m_browser->libraries.count, m_browser->session.userName);
#ifndef XF_NOUI
        if (m_shell.Ready())
            m_shell.Connect(m_api, this);
        else
        {
            m_images.Startup(m_pd3dDevice, config.host, config.port,
                             m_browser->session.accessToken);
            for (int i = 0; i < m_browser->libraries.count; ++i)
            {
                const char* id = m_browser->libraries.ids[i];
                m_images.Request(id, id, "Primary", 320, 480);
            }
        }
#endif
        // Maintenance hook (test harness only): restore_resume_N=<itemId>,<s>
        // in xenonfin.ini puts back a resume point that an old failed start
        // reset to 0. Uses the same session calls as normal playback.
        for (int n = 1; n <= 4; ++n)
        {
            char key[24];
            _snprintf(key, sizeof(key) - 1, "restore_resume_%d", n);
            key[sizeof(key) - 1] = '\0';
            std::string val;
            if (!ReadStrIni("game:\\xenonfin.ini", key, val)) continue;
            const size_t comma = val.find(',');
            if (comma == std::string::npos) continue;
            RestoreResume(val.substr(0, comma), atof(val.c_str() + comma + 1));
        }
        // Test hook: capture_seek=<itemId>,<seconds> saves the first 4 MiB of
        // a transcode opened at StartTimeTicks to game:\seekcap.mkv for
        // ffprobe on the PC (seek investigation).
        {
            std::string val;
            if (ReadStrIni("game:\\xenonfin.ini", "capture_seek", val))
            {
                const size_t comma = val.find(',');
                if (comma != std::string::npos)
                    CaptureSeek(val.substr(0, comma), atof(val.c_str() + comma + 1));
            }
        }
        if (g_autoResume && !g_autoplay.empty())
            StartPlayback(g_autoplay.c_str(), 0);
        return S_OK;
    }

    void CaptureSeek(const std::string& itemId, double seconds)
    {
        if (!m_api) return;
        Jellyfin::PlayRequest req;
        req.startSeconds = seconds;
        req.directMaxHeight = 480;
        req.directMaxKbps = 2000;
        req.maxHeight = g_maxHeight;
        req.maxKbps = g_videoKbps;
        req.allowDirectPlay = false;
        req.burnSubtitles = false;
        Jellyfin::Media media = m_api->GetMedia(itemId, req);
        if (!media.ok || media.transcodeUrl.empty())
        {
            Log::Write("CAPTURE SEEK no media: %s", media.error.c_str());
            return;
        }
        const std::string url = media.transcodeUrl + "&MaxWidth=640&MaxHeight=480";
        Log::Write("CAPTURE SEEK %.1f %s", seconds, RedactUrl(url).c_str());
        Http::Stream s;
        std::string err;
        const DWORD t0 = GetTickCount();
        if (!s.Open(url, m_api->Headers(), 0, err))
        {
            Log::Write("CAPTURE SEEK open failed %d %s", s.Status(), err.c_str());
            m_api->StopTranscode(media.playSessionId);
            return;
        }
        HANDLE f = CreateFileA("game:\\seekcap.mkv", GENERIC_WRITE, 0, NULL,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        static char buf[65536];
        int total = 0;
        DWORD firstByte = 0;
        while (f != INVALID_HANDLE_VALUE && total < 4 * 1048576 &&
               GetTickCount() - t0 < 30000)
        {
            Guard_Beat();
            const int n = s.Read(buf, sizeof(buf));
            if (n <= 0) break;
            if (total == 0) firstByte = GetTickCount() - t0;
            DWORD written = 0;
            WriteFile(f, buf, (DWORD)n, &written, NULL);
            total += n;
        }
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        s.Close();
        m_api->StopTranscode(media.playSessionId);
        Log::Write("CAPTURE SEEK wrote %d bytes, first byte %lu ms, total %lu ms", total,
                   (unsigned long)firstByte, (unsigned long)(GetTickCount() - t0));
    }

    void RestoreResume(const std::string& itemId, double seconds)
    {
        if (!m_api || itemId.empty() || seconds <= 0) return;
        Jellyfin::PlayRequest req;
        req.maxHeight = g_maxHeight;
        req.maxKbps = g_videoKbps;
        req.allowDirectPlay = false;
        Jellyfin::Media media = m_api->GetMedia(itemId, req);
        if (!media.ok)
        {
            Log::Write("RESTORE RESUME %s failed: %s", itemId.c_str(), media.error.c_str());
            return;
        }
        m_api->Report(media, Jellyfin::PLAY_START, seconds, true);
        m_api->Report(media, Jellyfin::PLAY_STOPPED, seconds, false);
        m_api->StopTranscode(media.playSessionId);
        Log::Write("RESTORE RESUME %s at %.1f s done", itemId.c_str(), seconds);
    }

    void FetchItems(const char* parentId, bool pushParent)
    {
        if (!m_browser) return;
        // The parent id points into m_items, which ParseItemsResponse clears;
        // copy it before doing anything else.
        const std::string parentCopy = parentId ? parentId : "";
        http::Request req;
        http::Response resp;
        char err[128] = "";
        if (!jellyfin::BuildItemsRequest(m_browser->config, m_browser->session,
                                         parentCopy.c_str(), req, err, sizeof(err)))
        { m_status = "ITEMS REQUEST FAILED"; return; }
        PlatformTransport transport;
        if (!transport.Perform(req, resp, err, sizeof(err)))
        { m_status = "ITEMS NETWORK FAILED"; return; }
        if (!jellyfin::ParseItemsResponse(resp, m_items, err, sizeof(err)))
        { m_status = "ITEMS PARSE FAILED"; return; }
        if (pushParent && !m_parentId.empty()) m_parentStack.push_back(m_parentId);
        m_parentId = parentCopy;
        g_itemSelection = 0; g_listTop = 0;
        g_browsingItems = true;
        m_status = "ITEMS";
        Log::Write("ITEMS parent=%s count=%d first=%s/%s", m_parentId.c_str(),
                   m_items.count, m_items.count ? m_items.types[0] : "",
                   m_items.count ? m_items.names[0] : "");
#ifndef XF_NOUI
        for (int i = 0; i < m_items.count && i < 24; ++i)
        {
            const char* id = m_items.ids[i];
            m_images.Request(id, id, "Primary", 240, 360);
        }
#endif
    }
    // Continue Watching from Jellyfin's own resume list for this user, so
    // progress from every client is included (not just this console).
    void FetchResumeItems()
    {
        if (!m_browser) return;
        http::Request req;
        http::Response resp;
        char err[128] = "";
        if (!jellyfin::BuildResumeRequest(m_browser->config, m_browser->session,
                                          req, err, sizeof(err)))
        { m_status = "RESUME REQUEST FAILED"; Log::Write("RESUME request failed: %s", err); return; }
        Log::Write("RESUME GET %s:%d%s", req.host, req.port, req.path);
        PlatformTransport transport;
        if (!transport.Perform(req, resp, err, sizeof(err)))
        { m_status = "RESUME NETWORK FAILED"; Log::Write("RESUME network failed: %s", err); return; }
        if (!jellyfin::ParseItemsResponse(resp, g_resumeItems, err, sizeof(err)))
        { m_status = "RESUME PARSE FAILED"; Log::Write("RESUME parse failed: status=%d %s", resp.status, err); return; }
        g_resumeMode = true;
        g_itemSelection = 0; g_listTop = 0;
        g_browsingItems = true;
        m_status = "CONTINUE WATCHING";
        Log::Write("RESUME items=%d first=%s", g_resumeItems.count,
                   g_resumeItems.count ? g_resumeItems.names[0] : "");
        for (int i = 0; i < g_resumeItems.count; ++i)   // once per load
            Log::Write("RESUME [%d] %s S%d E%d series=%s name=%s", i,
                       g_resumeItems.types[i], g_resumeItems.season[i],
                       g_resumeItems.episode[i], g_resumeItems.series[i],
                       g_resumeItems.names[i]);
    }

    void SaveQualityPreset()
    {
        const char* path = "game:\\xenonfin.ini";
        char text[8192];
        DWORD read = 0;
        text[0] = '\0';
        HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE)
        {
            ReadFile(f, text, sizeof(text) - 1, &read, NULL);
            CloseHandle(f);
            text[read] = '\0';
        }
        char output[8192];
        output[0] = '\0';
        int used = 0;
        bool wroteBitrate = false, wroteHeight = false;
        char* p = text;
        while (*p != '\0')
        {
            char* end = p;
            while (*end != '\0' && *end != '\r' && *end != '\n') ++end;
            char line[512];
            const size_t n = (size_t)(end - p);
            if (n < sizeof(line))
            {
                memcpy(line, p, n); line[n] = '\0';
                if (_strnicmp(line, "video_bitrate=", 14) == 0)
                {
                    _snprintf(line, sizeof(line) - 1, "video_bitrate=%d",
                              kPresetKbps[g_settingSelection]);
                    wroteBitrate = true;
                }
                else if (_strnicmp(line, "max_height=", 11) == 0)
                {
                    _snprintf(line, sizeof(line) - 1, "max_height=%d",
                              kPresetHeight[g_settingSelection]);
                    wroteHeight = true;
                }
                used += _snprintf(output + used, sizeof(output) - used - 1,
                                  "%s\r\n", line);
            }
            p = end;
            while (*p == '\r' || *p == '\n') ++p;
        }
        if (!wroteBitrate)
            used += _snprintf(output + used, sizeof(output) - used - 1,
                              "video_bitrate=%d\r\n",
                              kPresetKbps[g_settingSelection]);
        if (!wroteHeight)
            used += _snprintf(output + used, sizeof(output) - used - 1,
                              "max_height=%d\r\n",
                              kPresetHeight[g_settingSelection]);
        f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE)
        {
            DWORD written = 0;
            WriteFile(f, output, (DWORD)strlen(output), &written, NULL);
            FlushFileBuffers(f);
            CloseHandle(f);
        }
        g_videoKbps = kPresetKbps[g_settingSelection];
        g_maxHeight = kPresetHeight[g_settingSelection];
        Log::Write("SETTINGS preset=%s saved %d kbps %dp",
                   kPresetName[g_settingSelection], g_videoKbps, g_maxHeight);
    }

    // Stream URL forms. Parameter names verified in Jellyfin 12.3
    // VideosController.cs (docs/PHASE3_MEDIA.md). v0 caps the size because
    // the server's transcode profile has no MaxWidth/MaxHeight and otherwise
    // chose 1280x960 at low bitrates.
    std::string BuildStreamUrl(int variant, const char* itemId) const
    {
        // "&api_key=...&deviceId=..." exactly as GetMedia built it.
        std::string key;
        const size_t k = m_media.directUrl.find("&api_key=");
        if (k != std::string::npos) key = m_media.directUrl.substr(k);
        const std::string base = m_api->Base();
        char nums[160];
        _snprintf(nums, sizeof(nums) - 1,
                  "&VideoBitrate=%d&AudioBitrate=128000&MaxWidth=%d&MaxHeight=%d",
                  g_videoKbps * 1000, g_maxWidth, g_maxHeight);
        nums[sizeof(nums) - 1] = '\0';
        const std::string manual =
            "?MediaSourceId=" + m_media.mediaSourceId +
            "&VideoCodec=h264&AudioCodec=aac&AudioChannels=2" + nums +
            "&Static=false&AllowVideoStreamCopy=false&AllowAudioStreamCopy=false"
            "&SubtitleStreamIndex=-1&PlaySessionId=" + m_media.playSessionId + key +
            (g_playAudio >= 0 ? "&AudioStreamIndex=" + std::to_string((long long)g_playAudio) : std::string());
        switch (variant)
        {
        case 1: return m_media.transcodeUrl;
        case 2: return base + "/Videos/" + itemId + "/stream.mkv" + manual;
        case 3: return base + "/Videos/" + itemId + "/stream.mp4" + manual;
        case 4: return m_media.directUrl;
        case 5: return base + "/Videos/" + itemId + "/master.m3u8" + manual;
        default: return m_media.transcodeUrl + "&MaxWidth=640&MaxHeight=480";
        }
    }

    // Diagnose a failed stream start: open each URL form, read a few KB, log
    // the HTTP status (token redacted) and stop the server transcode again.
    // Returns the first playable form (0-3) that delivered bytes, else -1.
    int ProbeStreams(const char* itemId)
    {
        Log::Write("STREAM PROBE item=%s source=%s %s/%s %dx%d", itemId,
                   m_media.container.c_str(), m_media.videoCodec.c_str(),
                   m_media.audioCodec.c_str(), m_media.width, m_media.height);
        int found = -1;
        for (int v = 0; v < 6; ++v)
        {
            Guard_Beat();
            const std::string url = BuildStreamUrl(v, itemId);
            Http::Stream s;
            std::string err;
            const DWORD t0 = GetTickCount();
            const bool open = s.Open(url, m_api->Headers(), 0, err);
            int got = 0;
            if (open)
            {
                char buf[4096];
                for (int i = 0; i < 8 && got < 16384; ++i)
                {
                    const int n = s.Read(buf, sizeof(buf));
                    if (n <= 0) break;
                    got += n;
                }
            }
            const int status = s.Status();
            s.Close();
            Log::Write("STREAM PROBE v%d %s -> %d bytes=%d %lu ms %s | %s", v,
                       kVariantNames[v], status, got,
                       (unsigned long)(GetTickCount() - t0), err.c_str(),
                       RedactUrl(url).c_str());
            if (v != 4) m_api->StopTranscode(m_media.playSessionId);
            if (found < 0 && v <= 3 && status == 200 && got > 0) found = v;
        }
        Log::Write("STREAM PROBE result=%d", found);
        return found;
    }

    void StartPlayback(const char* itemId, double startSeconds,
                       double skipSeconds = 0.0)
    {
        if (!m_api) { m_status = "NO JELLYFIN CLIENT"; return; }
        Jellyfin::PlayRequest req;
        // Never use the engine's byte seek on a transcode (no Range support).
        req.startSeconds = 0.0;   // first ask only learns the resume point
        req.directMaxHeight = 480;
        req.directMaxKbps = 2000;
        // PlayRequest has maxHeight only; the server keeps 4:3 at this ceiling.
        req.maxHeight = g_maxHeight;
        req.maxKbps = g_videoKbps;
        req.allowDirectPlay = false;
        req.burnSubtitles = false;
        req.subtitleIndex = g_playSubs != Jellyfin::SUBS_DEFAULT ? g_playSubs
                          : g_subtitles ? Jellyfin::SUBS_DEFAULT : Jellyfin::SUBS_OFF;
        req.audioIndex = g_playAudio;
        req.liveTv = g_live;   // Live TV: the server opens the tuner (AutoOpenLiveStream)
        m_media = m_api->GetMedia(itemId, req);
        if (!m_media.ok || m_media.transcodeUrl.empty())
        {
            m_status = m_media.ok ? "NO TRANSCODE URL" : "PLAYBACKINFO FAILED";
            Log::Write("%s: %s", m_status.c_str(), m_media.error.c_str());
            ShowPlayError(m_media.ok ? "no stream from the server" : m_media.error);
            return;
        }
        // Ask before opening anything, so the server never starts a
        // transcode (and logs "Started playing") for a prompt.
        if (m_media.viewOffset > 1.0 && startSeconds == 0.0 && skipSeconds == 0.0 &&
            !g_autoResume && !g_seekRestart && !g_fromResume && !g_noPrompt)
        {
            g_pendingItem = itemId;
            g_resumePrompt = true;
            m_status = "RESUME?";
            return;
        }
        double playFrom = skipSeconds > 0.0 ? skipSeconds : startSeconds;
        if (g_fromResume && playFrom == 0.0 && m_media.viewOffset > 1.0)
            playFrom = m_media.viewOffset;
        // seek_mode 1 (default): the server starts the transcode at the
        // target (StartTimeTicks); the engine opens it with timeOffset =
        // target and NO engine seek. Verified 2026-12-15 by ffprobe of a
        // console capture: SPS present, AAC interleaved, PTS from 0. Earlier
        // failures passed the target as startSeconds, which also triggered
        // the engine's byte seek inside that stream.
        // seek_mode 0: old from-zero transcode + demux fast-forward (~1x).
        const bool offsetMode = g_seekMode == 1 && playFrom > 1.0;
        if (offsetMode)
        {
            req.startSeconds = playFrom;
            const double viewOffset = m_media.viewOffset;
            m_media = m_api->GetMedia(itemId, req);
            if (!m_media.ok || m_media.transcodeUrl.empty())
            {
                m_status = "PLAYBACKINFO FAILED";
                Log::Write("%s: %s", m_status.c_str(), m_media.error.c_str());
                ShowPlayError(m_media.error);
                return;
            }
            m_media.viewOffset = viewOffset;
        }
        // Live TV only works with the server's own URL (it carries LiveStreamId).
        std::string url = BuildStreamUrl(g_live ? 0 : g_urlVariant, itemId);
        if (offsetMode && g_urlVariant >= 2)
        {
            char ticks[48];
            _snprintf(ticks, sizeof(ticks) - 1, "&StartTimeTicks=%I64d",
                      (__int64)(playFrom * 10000000.0));
            ticks[sizeof(ticks) - 1] = '\0';
            url += ticks;
        }
        Log::Write("STREAM URL v%d %s %s %s %.1f", g_urlVariant,
                   kVariantNames[g_urlVariant], RedactUrl(url).c_str(),
                   offsetMode ? "offset" : "skip", playFrom);

        std::vector<std::string> urls;
        urls.push_back(url);
        std::vector<std::wstring> labels;
        labels.push_back(L"Jellyfin transcode");
        g_lastPlayFrom = playFrom;
        g_shownSinceOpen = false;
        g_openTick = GetTickCount();
        if (!g_seekRestart) { g_startReported = false; g_pendingSeek = 0; }
        // Open(urls, labels, headers, startSeconds, timeOffset, duration, skip)
        m_player.Open(urls, labels, m_api->Headers(), 0.0,
                      offsetMode ? playFrom : 0.0, m_media.duration,
                      offsetMode ? 0.0 : playFrom);
        // FFPlayer::Open re-reads XGetVideoMode and resets m_tvAspect, so set
        // the real output shape AFTER Open.
        m_player.SetTvAspect(m_real4by3 ? 4.0f / 3.0f : 16.0f / 9.0f);
        m_player.SetAspect(FFPlayer::ASPECT_AUTO);   // widescreen letterboxed
        g_appliedMode = -1;
        m_playSessionId = m_media.playSessionId;
        m_currentItem = itemId;
        g_inPlayback = true;
        g_wasActive = true;
        m_status = "PLAYING";
        m_progressTick = GetTickCount();
        Log::Write("Playback started item=%s from %.1f via %s %dx%d %d kbps",
                   itemId, playFrom, m_media.container.c_str(),
                   g_maxWidth, g_maxHeight, g_videoKbps);
    }
#ifndef XF_NOUI
    // nxe::Host: the shell chose the start point (resume or beginning).
    // nxe::Host: playback controls bar (A6).
    virtual void PlayerCommand(int cmd, int a, int b)
    {
        if (!g_inPlayback) return;
        switch (cmd)
        {
        case nxe::CMD_PAUSE: m_player.TogglePause(); break;
        case nxe::CMD_STOP: UserStop(); break;
        case nxe::CMD_SEEK: g_pendingSeek += a; g_pendingSeekTick = GetTickCount(); break;
        case nxe::CMD_TRACKS:
            // Same restart as a seek, at the current position, with the new tracks.
            g_playAudio = a;
            g_playSubs = b;
            Log::Write("TRACKS SWITCH audio=%d subs=%d", a, b);
            SeekBy(0);
            break;
        case nxe::CMD_VOLUME:
            m_player.SetVolume(a / 100.0f);
            break;
        case nxe::CMD_INFO:
            g_playerText = a != 0;
            Log::Write("PLAYER TEXT visible=%d", g_playerText ? 1 : 0);
            break;
        }
    }

    virtual void PlayItem(const Jellyfin::Item& item, double fromSeconds, int audioIndex, int subtitleIndex)
    {
        if (g_inPlayback)
        {
            // Previous/Next episode from the controls: end this one properly first.
            const double at = PlayPosition();
            m_player.Stop();
            FinishReporting(at);
            g_inPlayback = false;
            g_pendingSeek = 0;
            Log::Write("SWITCH ITEM after %.1f s", at);
        }
        g_playAudio = audioIndex;   // kept for seek restarts of this item
        g_playSubs = subtitleIndex;
        g_bitrateRetries = 0;
        g_probedItem.clear();
        g_live = item.type == "channel";
        g_music = item.type == "track";
        g_noPrompt = true;
        if (g_music) StartMusic(item);
        else StartPlayback(item.id.c_str(), g_live ? 0.0 : (fromSeconds > 0 ? fromSeconds : 0.0));
        g_noPrompt = false;
        if (!g_inPlayback) g_live = g_music = false;
        if (g_inPlayback)
        {
            m_shell.SetPlaying(true);
            m_shell.BarPoke(GetTickCount());
        }
    }

    // nxe::Host: Jellyfin dashboard Playstate (PlaystateCommand.cs). Live TV
    // takes only Stop; Next/Previous move through a music queue.
    virtual void RemoteCommand(const std::string& c)
    {
        const DWORD now = GetTickCount();
        if (!g_inPlayback) { Log::Write("REMOTE CMD %s ignored (nothing playing)", c.c_str()); return; }
        if (c == "Stop") { Log::Write("REMOTE CMD Stop"); UserStop(); return; }
        if (c == "NextTrack" || c == "PreviousTrack")
        {
            const bool ok = g_music && m_shell.MusicNext(c == "NextTrack" ? 1 : -1);
            Log::Write("REMOTE CMD %s %s", c.c_str(), ok ? "ok" : "ignored");
            return;
        }
        const bool paused = m_player.IsPaused();
        const bool toggle = !g_live && ((c == "Pause" && !paused) || (c == "Unpause" && paused) || c == "PlayPause");
        Log::Write("REMOTE CMD %s paused=%d -> %s", c.c_str(), paused ? 1 : 0, toggle ? "toggle" : "ignored");
        if (!toggle) return;
        m_player.TogglePause();
        m_shell.BarPoke(now);
        m_progressTick = now - 10000;   // report the new state on the next frame
    }

    // A song: Jellyfin AudioController GET /Audio/{id}/stream.{container}
    // converted to AAC in Matroska (the same demuxer/decoder as the video
    // transcodes). The token goes in the Authorization header, not the URL.
    void StartMusic(const Jellyfin::Item& item)
    {
        if (!m_api) return;
        m_media = Jellyfin::Media();
        m_media.ok = true;
        m_media.itemId = item.id;
        m_media.mediaSourceId = item.id;
        char sid[40];
        _snprintf(sid, sizeof(sid) - 1, "%08lx%08lx", (unsigned long)GetTickCount(), (unsigned long)(rand() * 65537u));
        sid[sizeof(sid) - 1] = '\0';
        m_media.playSessionId = sid;
        m_media.duration = item.durationMs / 1000.0;
        m_media.container = "mkv";
        m_media.audioCodec = "aac";
        m_media.title = item.title;
        const std::string url = m_api->Base() + "/Audio/" + item.id + "/stream.mkv?AudioCodec=aac&AudioBitrate=192000"
                                "&AudioChannels=2&MaxAudioChannels=2&Static=false&PlaySessionId=" + m_media.playSessionId +
                                "&DeviceId=" + jellyfin::DeviceId();
        Log::Write("MUSIC URL %s (%.0f s)", RedactUrl(url).c_str(), m_media.duration);
        std::vector<std::string> urls(1, url);
        std::vector<std::wstring> labels(1, std::wstring(L"Jellyfin audio"));
        g_lastPlayFrom = 0;
        g_shownSinceOpen = false;
        g_openTick = GetTickCount();
        g_startReported = false;
        g_pendingSeek = 0;
        m_player.Open(urls, labels, m_api->Headers(), 0.0, 0.0, m_media.duration, 0.0);
        m_playSessionId = m_media.playSessionId;
        m_currentItem = item.id;
        g_inPlayback = true;
        g_wasActive = true;
        m_status = "PLAYING";
        m_progressTick = GetTickCount();
        Log::Write("Playback started song=%s", item.id.c_str());
    }

    void PlaybackEnded()
    {
        g_live = g_music = false;
        m_shell.SetPlaying(false);
        m_shell.OnPlaybackEnded();
    }

    // HTTP 401 while signed in: the token expired or was revoked (for example
    // from the Jellyfin dashboard). Stop playback and open the login page.
    void CheckSessionExpired()
    {
        const long n = Http::UnauthorizedCount();
        if (n == g_seen401) return;
        g_seen401 = n;
        if (!m_api || !m_shell.Ready() || m_shell.LoginActive()) return;
        Log::Write("AUTH HTTP 401 (count %ld): sign-in expired, login page", n);
        if (g_inPlayback) UserStop();
        g_seen401 = Http::UnauthorizedCount();   // the stop report may 401 too
        m_status = "LOGIN";
        m_shell.SessionExpired("Your sign-in has expired. Please sign in again.");
    }

    // Playback could not start or broke off: tell the user on screen (Xbox
    // pop-up), not only in the log. Skipped for a 401 (the login page opens).
    void ShowPlayError(const std::string& detail)
    {
        if (!m_shell.Ready() || Http::UnauthorizedCount() != g_seen401) return;
        std::wstring text = L"XenonFin: couldn't play this item";
        if (!detail.empty())
            text += L" (" + std::wstring(detail.begin(), detail.end()) + L")";
        m_shell.Notify(text);
    }

    // nxe::Host: Options changed. Applies them and rewrites only these keys
    // in game:\xenonfin.ini (other lines are kept as they are).
    virtual void ApplySettings(const nxe::Settings& s)
    {
        g_settingSelection = s.quality & 3;
        g_videoKbps = kPresetKbps[g_settingSelection];
        g_maxHeight = kPresetHeight[g_settingSelection];
        g_displayMode = s.display % 3;
        g_playerText = s.stats != 0;
        g_subtitles = s.subtitles ? 1 : 0;
        for (int i = 0; i < 4; ++i) g_safe[i] = s.safe[i];
        g_liveTvRow = s.liveTv ? 1 : 0;
        g_musicRow = s.music ? 1 : 0;
        const char* const keys[11] = { "video_bitrate", "max_height", "display_mode", "player_text", "subtitles",
                                       "left", "top", "right", "bottom", "live_tv", "music" };
        const int values[11] = { g_videoKbps, g_maxHeight, g_displayMode, g_playerText ? 1 : 0, g_subtitles,
                                 g_safe[0], g_safe[1], g_safe[2], g_safe[3], g_liveTvRow, g_musicRow };
        const bool ok = WriteIniValues("game:\\xenonfin.ini", keys, values, 11);
        Log::Write("SETTINGS saved=%d %d kbps %dp display=%s stats=%d subs=%d edges L%d T%d R%d B%d live_tv=%d music=%d", ok ? 1 : 0,
                   g_videoKbps, g_maxHeight, kDisplayNames[g_displayMode], g_playerText ? 1 : 0, g_subtitles,
                   g_safe[0], g_safe[1], g_safe[2], g_safe[3], g_liveTvRow, g_musicRow);
    }

    // nxe::Host: sign in again with the account in jellyfin.ini after Sign Out.
    // The old client is not deleted: worker tasks may still hold it.
    virtual Jellyfin::Client* SignIn()
    {
        if (!m_browser || !m_browser->config.password[0] || !m_browser->Authenticate()) return NULL;
        char baseUrl[256];
        _snprintf(baseUrl, sizeof(baseUrl) - 1, "http://%s:%d%s", m_browser->config.host,
                  m_browser->config.port, m_browser->config.basePath);
        baseUrl[sizeof(baseUrl) - 1] = '\0';
        m_api = new Jellyfin::Client(baseUrl, m_browser->session.accessToken,
                                     jellyfin::DeviceId(), m_browser->session.userId);
        return m_api;
    }

    // nxe::Host: login page, user name + password (POST /Users/AuthenticateByName,
    // JellyfinAuth::Login). jellyfin.ini keeps the account as before; the
    // password is never logged.
    virtual Jellyfin::Client* LoginPassword(const std::string& server, const std::wstring& user,
                                            const std::wstring& password, std::string& error)
    {
        if (!m_browser) return NULL;
        const std::string u = Utf8(user), p = Utf8(password);
        JellyfinAuth::Session s;
        if (!JellyfinAuth::Login(server, jellyfin::DeviceId(), u, p, s, error)) return NULL;
        Jellyfin::Client* api = ApplySession(server, s.token, s.userId, Utf8(s.username), true);
        if (!api) { error = "The server's reply was too long."; return NULL; }
        if (u.size() < sizeof(m_browser->config.username) && p.size() < sizeof(m_browser->config.password))
        {
            strcpy_s(m_browser->config.username, sizeof(m_browser->config.username), u.c_str());
            strcpy_s(m_browser->config.password, sizeof(m_browser->config.password), p.c_str());
        }
        const char* const keys[3] = { "server", "username", "password" };
        const std::string values[3] = { server, u, p };
        const bool saved = WriteIniStrings("game:\\jellyfin.ini", keys, values, 3);
        Log::Write("SIGN IN password user='%s' ok saved=%d", u.c_str(), saved ? 1 : 0);
        return api;
    }

    // nxe::Host: login page, Quick Connect token. jellyfin.ini gets the server
    // and user with no password, so the next launch uses auth.ini.
    virtual Jellyfin::Client* LoginToken(const std::string& server, const std::string& token,
                                         const std::string& userId, const std::wstring& userName,
                                         std::string& error)
    {
        if (!m_browser) return NULL;
        Jellyfin::Client* api = ApplySession(server, token, userId, Utf8(userName), true);
        if (!api) { error = "The server's reply was too long."; return NULL; }
        m_browser->config.password[0] = '\0';
        const char* const keys[3] = { "server", "username", "password" };
        const std::string values[3] = { server, Utf8(userName), std::string() };
        const bool saved = WriteIniStrings("game:\\jellyfin.ini", keys, values, 3);
        Log::Write("SIGN IN quick connect user='%s' ok saved=%d", Utf8(userName).c_str(), saved ? 1 : 0);
        return api;
    }

    // nxe::Host: after Sign Out the saved token no longer works.
    virtual void ForgetSignIn()
    {
        AuthStore store;
        if (!store.Load("game:\\auth.ini") || store.token.empty()) return;
        store.token.clear();
        Log::Write("SIGN OUT auth.ini token cleared=%d", store.Save("game:\\auth.ini") ? 1 : 0);
    }

    virtual bool HasSavedPassword() { return m_browser && m_browser->config.password[0] != '\0'; }
    virtual std::string ServerUrl() { return m_serverUrl; }
    virtual std::string DeviceId() { return jellyfin::DeviceId(); }

    virtual std::wstring UserName()
    {
        return m_browser ? xf::Fonts::FromUtf8(m_browser->session.userName) : std::wstring();
    }
#else
    void PlaybackEnded() {}
    void CheckSessionExpired() {}
    void ShowPlayError(const std::string&) {}
#endif
    // Apply the chosen display mode to the engine's existing aspect logic
    // (FFPlayer.cpp:1209-1220): AUTO = full frame letterboxed, STRETCH = fill
    // height, ZOOM = crop sides to fill the 4:3 screen. No framebuffer change.
    void ApplyDisplayMode(bool force = false)
    {
        if (!g_inPlayback || !m_player.IsActive()) return;
        if (!force && g_appliedMode == g_displayMode) return;
        FFPlayer::Stats st;
        m_player.GetStats(st);
        const double dar = g_testDar > 0 ? g_testDar : m_player.SourceDar();
        int mode = FFPlayer::ASPECT_AUTO;
        if (g_displayMode == 1) mode = FFPlayer::ASPECT_STRETCH;
        else if (g_displayMode == 2) mode = FFPlayer::ASPECT_ZOOM;
        g_appliedMode = g_displayMode;
        m_player.SetAspect(mode);
        Log::Write("DISPLAY MODE %s engine=%d DAR=%.3f (test %.2f) frame=%dx%d tv=%.3f",
                   kDisplayNames[g_displayMode], mode, dar, g_testDar,
                   st.width, st.height, m_player.TvAspect());
    }

    // Jellyfin transcode streams ignore Range requests (HTTP 200, not 206), so
    // FFPlayer's byte seek misaligns and the demuxer stalls. Seek instead by
    // asking the server for a fresh transcode at the target time - the same
    // proven PlaybackInfo path used at start.
    void SeekBy(int delta)
    {
        if (!g_inPlayback || m_currentItem.empty()) return;
        g_lastSeekTick = GetTickCount();
        // From the intended position: a second press during a fast-forward
        // must add to the first target, not to the catch-up position.
        double target = PlayPosition() + delta;
        if (target < 0) target = 0;
        const double dur = m_player.Duration();
        if (dur > 0 && target > dur - 5) target = dur - 5;
        Log::Write("RESTART SEEK %.1f %+d -> %.1f", m_player.Position(), delta,
                   target);
        // Restart the proven from-zero transcode, then fast-forward demuxed
        // packets to the target. A transcode opened at StartTimeTicks cannot
        // be decoded by this FFmpeg build (no SPS in its Matroska header).
        m_player.Stop();
        if (m_api) m_api->StopTranscode(m_playSessionId);   // end the old ffmpeg
        g_seekRestart = true;
        StartPlayback(m_currentItem.c_str(), 0.0, target);
        g_seekRestart = false;
    }

#ifndef XF_NOUI
    // Media remote (small Xbox 360 remote, logged 2026-12-15 with Options >
    // Remote; VK codes xam.h). Returns pad bits to feed into the normal input
    // path; media keys act directly. OK sends VK_PAD_START, so it means A.
    WORD RemoteKey(WORD vk, DWORD now)
    {
        WORD bits = 0;
        switch (vk)
        {
        case VK_PAD_DPAD_UP: bits = XINPUT_GAMEPAD_DPAD_UP; break;
        case VK_PAD_DPAD_DOWN: bits = XINPUT_GAMEPAD_DPAD_DOWN; break;
        case VK_PAD_DPAD_LEFT: bits = XINPUT_GAMEPAD_DPAD_LEFT; break;
        case VK_PAD_DPAD_RIGHT: bits = XINPUT_GAMEPAD_DPAD_RIGHT; break;
        case VK_PAD_A: case VK_PAD_START: bits = XINPUT_GAMEPAD_A; break;    // A and OK
        case VK_PAD_B: case VK_PAD_BACK: bits = XINPUT_GAMEPAD_B; break;     // B and Back
        case VK_PAD_X: bits = XINPUT_GAMEPAD_X; break;
        case VK_PAD_Y: bits = XINPUT_GAMEPAD_Y; break;
        case 0x0013: case VK_PLAY:   // the remote's Play and Pause (0x13 / 0xFA)
            if (g_inPlayback && g_live) m_shell.BarPoke(now);   // Live TV can't pause
            else if (g_inPlayback) { m_player.TogglePause(); m_shell.BarPoke(now); }
            else bits = XINPUT_GAMEPAD_Y;   // menus: play the focused item
            break;
        case VK_STOP: if (g_inPlayback) UserStop(); break;
        case VK_REWIND: if (g_inPlayback && !g_live && !g_music) { g_pendingSeek -= 30; g_pendingSeekTick = now; m_shell.BarPoke(now); } break;
        case VK_FASTFWD: if (g_inPlayback && !g_live && !g_music) { g_pendingSeek += 30; g_pendingSeekTick = now; m_shell.BarPoke(now); } break;
        // Replay / Skip like the Xbox 360 video player: back 7 s, ahead 30 s.
        case VK_REPLAY: if (g_inPlayback && g_music) { if (!m_shell.MusicNext(-1)) m_shell.BarPoke(now); }
            else if (g_inPlayback && !g_live) { g_pendingSeek -= 7; g_pendingSeekTick = now; m_shell.BarPoke(now); } break;
        case VK_SKIP: if (g_inPlayback && g_music) m_shell.MusicNext(1);
            else if (g_inPlayback && !g_live) { g_pendingSeek += 30; g_pendingSeekTick = now; m_shell.BarPoke(now); } break;
        case VK_INFO: if (g_inPlayback) m_shell.TogglePlayInfo(); else m_shell.RemoteInfo(); break;
        case VK_DISPLAY:
            if (g_inPlayback) { g_displayMode = (g_displayMode + 1) % 3; ApplyDisplayMode(true); ShowDisplayOsd(now); }
            break;
        case VK_DVDMENU: if (g_inPlayback) bits = XINPUT_GAMEPAD_START; break;   // opens/closes the controls
        case VK_TITLE: if (!g_inPlayback) m_shell.RemoteHome(); break;
        }
        int dup = 0;
        for (int b = 0; b < 16; ++b)
            if (bits & (1 << b))
            {
                if (now - g_padSeen[b] < 150) { bits &= (WORD)~(1 << b); dup = 1; }   // also seen as a pad press
                else g_remoteSent[b] = now;
            }
        Log::Write("REMOTE MAP vk=0x%04X -> bits=0x%04X%s%s", vk, bits, dup ? " (dup of pad)" : "",
                   g_inPlayback ? " playback" : "");
        return bits;
    }
#endif

    // Y / remote Display: the new mode in the grey corner box (no bar).
    void ShowDisplayOsd(DWORD now)
    {
#ifndef XF_NOUI
        static const wchar_t* const names[3] = { L"Letterbox", L"Stretch", L"Zoom" };
        m_shell.ShowOsd(names[g_displayMode % 3], now);
#else
        (void)now;
#endif
    }

    // Stop by the user (B, or Stop in the controls): report, back to the menu.
    void UserStop()
    {
        const double at = PlayPosition();
        m_player.Stop();
        FinishReporting(at);
        g_inPlayback = false;
        g_wasActive = false;
        g_pendingSeek = 0;
        m_status = "STOPPED";
        Log::Write("[RESULT] STOPPED - user stop at %.1f s", at);
        PlaybackEnded();
    }

    // Position to show/report: until the first frame of the current stream
    // is on screen (fast-forward in progress) it is the target position.
    double PlayPosition() const
    {
        return g_shownSinceOpen ? m_player.Position() : g_lastPlayFrom;
    }

    // End of a user playback: "Stopped" only if "Started" was sent, else
    // just end the server transcode (no activity entry, resume point kept).
    void FinishReporting(double position)
    {
        if (!m_api) return;
        if (g_startReported)
            m_api->Report(m_media, Jellyfin::PLAY_STOPPED, position, false);   // with LiveStreamId: the server closes it
        else
        {
            m_api->StopTranscode(m_playSessionId);
            m_api->CloseLiveStream(m_media.liveStreamId);   // Live TV that never started: free the tuner
        }
        g_startReported = false;
    }

    virtual HRESULT Update()
    {
        Guard_Beat();
        const DWORD now = GetTickCount();
        // Frame-section profile: the worst frame of each second is logged
        // when it exceeds 50 ms (stall attribution, U4).
        if (g_prof.start)
        {
            const DWORD total = now - g_prof.start;
            if (total > g_profWorst.total) { g_profWorst = g_prof; g_profWorst.total = total; }
        }
        if (now - g_profLogTick >= 1000)
        {
            if (g_profWorst.total > 50)
                Log::Write("UI STALL worst=%lu ms (old_img %lu, pump %lu, input %lu, draw %lu, present %lu) log_io_max=%lu",
                           g_profWorst.total, g_profWorst.oldImg, g_profWorst.pump, g_profWorst.input,
                           g_profWorst.draw, g_profWorst.present, Log::TakeMaxIoMs());
            g_profWorst = FrameProf();
            g_profLogTick = now;
        }
        g_prof = FrameProf();
        g_prof.start = now;
        CheckSessionExpired();
#ifndef XF_NOUI
        if (!m_shell.Ready())
#endif
        {
            m_images.Update(now);
            m_images.TickStats(now);
        }
        g_prof.oldImg = GetTickCount() - now;
        g_script.Tick();
        Pad* pad = ReadPads();
        WORD pressed = (WORD)(pad->wPressedButtons | g_script.pressed);
        const WORD held = (WORD)(pad->wButtons | g_script.held);
#ifndef XF_NOUI
        {
            // Media remote and other key sources (XuiKeyboard.cpp:108 pattern;
            // XInputGetKeystroke xbox.h:307, XINPUT_FLAG_ANYDEVICE xinputdefs.h).
            // Remote keys become pad presses or media actions (RemoteKey).
            for (int b = 0; b < 16; ++b)
                if (pad->wPressedButtons & (1 << b))
                {
                    g_padSeen[b] = now;
                    // The same press already came from the remote: do not double it.
                    if (now - g_remoteSent[b] < 150) pressed &= (WORD)~(1 << b);
                }
            XINPUT_KEYSTROKE ks;
            for (int k = 0; k < 16 && XInputGetKeystroke(XUSER_INDEX_ANY, XINPUT_FLAG_ANYDEVICE, &ks) == ERROR_SUCCESS; ++k)
            {
                if ((ks.Flags & XINPUT_KEYSTROKE_REMOTE) && (ks.Flags & (XINPUT_KEYSTROKE_KEYDOWN | XINPUT_KEYSTROKE_REPEAT)))
                    pressed |= RemoteKey(ks.VirtualKey, now);
            }
        }
        {
            const DWORD t = GetTickCount();
            m_shell.Pump(now);
            g_prof.pump = GetTickCount() - t;
        }
#endif

        if (g_inPlayback)
        {
            bool eaten = false;   // taken by the controls row of the bar (A6)
#ifndef XF_NOUI
            if (m_shell.Ready())
            {
                const bool wasPlaying = g_inPlayback;
                eaten = m_shell.PlaybackInput(pressed, held, now);
                if (wasPlaying && !g_inPlayback) return S_OK;   // Stop pressed in the controls
            }
#endif
            if (!eaten && (pressed & XINPUT_GAMEPAD_A)) m_player.TogglePause();
            // Quick presses add up; the seek runs 600 ms after the last one.
            if (!eaten && (pressed & XINPUT_GAMEPAD_DPAD_RIGHT)) { g_pendingSeek += 30; g_pendingSeekTick = now; }
            if (!eaten && (pressed & XINPUT_GAMEPAD_DPAD_LEFT)) { g_pendingSeek -= 30; g_pendingSeekTick = now; }
            if (g_pendingSeek != 0 && now - g_pendingSeekTick >= 600)
            {
                const int delta = g_pendingSeek;
                g_pendingSeek = 0;
                Log::Write("SEEK REQUEST %+d s", delta);
                SeekBy(delta);
                return S_OK;
            }
            if (!eaten && (pressed & XINPUT_GAMEPAD_Y))
            {
                // No source-shape gate: on 2026-12-15 the gate read a 16:9
                // stream as 4:3 and swallowed every press. On a 4:3 source
                // all three modes simply look the same.
                g_displayMode = (g_displayMode + 1) % 3;
                ApplyDisplayMode(true);
                ShowDisplayOsd(now);
            }
            if (!eaten && (pressed & XINPUT_GAMEPAD_X))
            {
                g_playerText = !g_playerText;
                Log::Write("PLAYER TEXT visible=%d", g_playerText ? 1 : 0);
            }
            if (!eaten && (pressed & XINPUT_GAMEPAD_B))
            {
                UserStop();
                return S_OK;
            }
            if ((held & (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) ==
                (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START))
            {
                const double at = PlayPosition();
                m_player.Stop();
                FinishReporting(at);
                Guard_ExitAfter(1000);
                return S_OK;
            }
            if (g_seekTest == 1 && m_player.IsActive() &&
                m_player.Position() > 5.0)
            {
                g_seekTest = 2;
                Log::Write("AUTORUN SEEK +30 at %.1f", m_player.Position());
                SeekBy(30);
            }
            m_player.Update();
            ApplyDisplayMode();
            if (!g_shownSinceOpen && m_player.IsActive() &&
                !m_player.IsBuffering() && !m_player.IsSkipping())
            {
                g_shownSinceOpen = true;
#ifndef XF_NOUI
                m_shell.BarPoke(GetTickCount());   // show the bar for a moment on start
#endif
                Log::Write("FIRST FRAME at %.1f s (target %.1f) after %lu ms",
                           m_player.Position(), g_lastPlayFrom,
                           (unsigned long)(GetTickCount() - g_openTick));
                if (!g_startReported && m_api)
                {
                    m_api->Report(m_media, Jellyfin::PLAY_START,
                                  m_player.Position(), false);
                    g_startReported = true;
                }
                m_progressTick = GetTickCount();
                if (g_testRemote == 0 && g_music) g_testRemoteTick = GetTickCount();
            }
            if (g_testRemote >= 0 && g_testRemote < 3 && g_testRemoteTick && m_api)
            {
                // TEST ONLY: what the dashboard's buttons do, POST
                // /Sessions/{id}/Playing/{command} (SessionController.cs),
                // so the Playstate path is checked end to end without a person.
                static const char* const cmds[3] = { "Pause", "Unpause", "Stop" };
                static const DWORD at[3] = { 6000, 10000, 14000 };
                if (GetTickCount() - g_testRemoteTick >= at[g_testRemote])
                {
                    const char* cmd = cmds[g_testRemote++];
                    Json::Value j;
                    std::string err;
                    const Http::Response s = Http::Get(m_api->Base() + "/Sessions?deviceId=" + Http::Escape(jellyfin::DeviceId()),
                                                       m_api->Headers(), 5000);
                    int status = 0;
                    if (Json::Parse(s.body, j, err) && j.Size())
                        status = Http::Request("POST", m_api->Base() + "/Sessions/" + j[0]["Id"].Str() + "/Playing/" + cmd,
                                               m_api->Headers(), std::string(), 5000).status;
                    Log::Write("TEST REMOTE %s -> HTTP %d", cmd, status);
                }
            }
            if (m_api && g_startReported &&
                GetTickCount() - m_progressTick >= 10000)
            {
                m_progressTick = GetTickCount();
                m_api->Report(m_media, Jellyfin::PLAY_PROGRESS,
                              PlayPosition(), m_player.IsPaused());
            }
            if (g_wasActive && !m_player.IsActive())
            {
                g_wasActive = false;
                g_inPlayback = false;
                const bool neverShown = !g_shownSinceOpen;
                FinishReporting(PlayPosition());
#ifndef XF_NOUI
                if (g_music && !m_player.Failed() && m_shell.MusicNext(1))
                {
                    Log::Write("[RESULT] SONG DONE at %.1f s, next in queue", m_player.Position());
                    return S_OK;   // the next song is playing
                }
#endif
                if (m_player.Failed() && !m_currentItem.empty() && !g_live && !g_music &&
                    neverShown && g_probedItem != m_currentItem)
                {
                    // The stream never started. Find out which URL form the
                    // server accepts (once per item) instead of blind retries.
                    g_probedItem = m_currentItem;
                    const int v = ProbeStreams(m_currentItem.c_str());
                    if (v >= 0 && v != g_urlVariant)
                    {
                        g_urlVariant = v;
                        Log::Write("STREAM VARIANT now v%d %s", v, kVariantNames[v]);
                        g_seekRestart = true;
                        StartPlayback(m_currentItem.c_str(), 0, g_lastPlayFrom);
                        g_seekRestart = false;
                        return S_OK;
                    }
                }
                if (m_player.Failed())
                {
                    m_status = "SERVER ERROR - " + m_player.Error();
                    Log::Write("[RESULT] FAILED - %s", m_player.Error().c_str());
                    ShowPlayError(m_player.Error());
                }
                else
                    Log::Write("[RESULT] COMPLETED - end of playback at %.1f s",
                               m_player.Position());
                PlaybackEnded();
                if (g_autorun) Guard_ExitAfter(1500);
            }
            return S_OK;
        }

        if (g_resumePrompt)
        {
            if ((pressed & XINPUT_GAMEPAD_A) != 0)
            {
                g_resumePrompt = false;
                StartPlayback(g_pendingItem.c_str(), m_media.viewOffset);
            }
            else if ((pressed & XINPUT_GAMEPAD_B) != 0)
            {
                g_resumePrompt = false;
                g_seekRestart = true;   // from the start: no second prompt
                StartPlayback(g_pendingItem.c_str(), 0);
                g_seekRestart = false;
            }
            return S_OK;
        }
        // The old settings screen (X) only exists without the NXE shell;
        // the shell has its own Options row.
        if (!g_inPlayback && !g_resumePrompt && (pressed & XINPUT_GAMEPAD_X)
#ifndef XF_NOUI
            && !ShellOn()
#endif
            )
            g_settings = !g_settings;
        if (g_settings && !g_inPlayback && !g_resumePrompt)
        {
            if (pressed & XINPUT_GAMEPAD_DPAD_DOWN) ++g_settingSelection;
            if (pressed & XINPUT_GAMEPAD_DPAD_UP) --g_settingSelection;
            if (g_settingSelection < 0) g_settingSelection = 3;
            if (g_settingSelection > 3) g_settingSelection = 0;
            if (pressed & XINPUT_GAMEPAD_A) SaveQualityPreset();
            return S_OK;
        }
#ifndef XF_NOUI
        if (ShellOn())
        {
            const DWORD t = GetTickCount();
            m_shell.Update(pressed, held, now);
            g_prof.input = GetTickCount() - t;
            if ((pad->wButtons & (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) ==
                (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START))
                Guard_ExitAfter(1000);
            return S_OK;
        }
#endif

        if (g_browsingItems)
        {
            if (pressed & XINPUT_GAMEPAD_DPAD_DOWN) ++g_itemSelection;
            if (pressed & XINPUT_GAMEPAD_DPAD_UP) --g_itemSelection;
            const jellyfin::Items& listed = g_resumeMode ? g_resumeItems : m_items;
            if (listed.count > 0)
            {
                if (g_itemSelection < 0) g_itemSelection = listed.count - 1;
                if (g_itemSelection >= listed.count) g_itemSelection = 0;
            }
            if ((pressed & XINPUT_GAMEPAD_B) != 0)
            {
                if (g_resumeMode)
                {
                    g_resumeMode = false;
                    g_browsingItems = false;
                    m_status = "LIBRARIES";
                    return S_OK;
                }
                if (!m_parentStack.empty())
                {
                    const std::string parent = m_parentStack.back();
                    m_parentStack.pop_back();
                    FetchItems(parent.c_str(), false);
                }
                else
                {
                    g_browsingItems = false;
                    m_status = "LIBRARIES";
                }
            }
            if ((pressed & XINPUT_GAMEPAD_A) != 0 && listed.count > 0)
            {
                const char* type = listed.types[g_itemSelection];
                Log::Write("ITEM SELECT type=%s name=%s id=%s", type,
                           listed.names[g_itemSelection],
                           listed.ids[g_itemSelection]);
                if (_stricmp(type, "Movie") == 0 ||
                    _stricmp(type, "Episode") == 0 ||
                    _stricmp(type, "Video") == 0)
                {
                    g_bitrateRetries = 0;
                    g_probedItem.clear();
                    g_fromResume = g_resumeMode;
                    StartPlayback(listed.ids[g_itemSelection], 0);
                    g_fromResume = false;
                }
                else
                    FetchItems(listed.ids[g_itemSelection], true);
            }
        }
        else
        {
            if (pressed & XINPUT_GAMEPAD_DPAD_DOWN) ++g_selection;
            if (pressed & XINPUT_GAMEPAD_DPAD_UP) --g_selection;
            if (pressed & XINPUT_GAMEPAD_DPAD_RIGHT) ++g_selection;
            if (pressed & XINPUT_GAMEPAD_DPAD_LEFT) --g_selection;
            const int count = (m_browser ? m_browser->libraries.count : 0) + 1;
            if (count > 0)
            {
                if (g_selection < 0) g_selection = count - 1;
                if (g_selection >= count) g_selection = 0;
            }
            if ((pressed & XINPUT_GAMEPAD_A) != 0 && count > 0)
            {
                if (g_selection == 0) FetchResumeItems();
                else FetchItems(m_browser->libraries.ids[g_selection - 1], false);
            }
        }
        if ((pad->wButtons & (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) ==
            (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START))
        {
            Guard_ExitAfter(1000);
            return S_OK;
        }
        return S_OK;
    }
    // Procedural controller-button icon: a coloured disc plus the button's
    // letter drawn from glyph bits, all from solid quads (no texture path).
    void DrawButtonIcon(char button, float x, float y, float d, DWORD color)
    {
        const float s = m_uiScale;
        Draw::Rect(x + d * 0.25f, y, x + d * 0.75f, y + d, color);
        Draw::Rect(x, y + d * 0.25f, x + d, y + d * 0.75f, color);
        Draw::Rect(x + d * 0.12f, y + d * 0.12f, x + d * 0.88f,
                   y + d * 0.88f, color);
        const unsigned char* glyph = ui::Glyph(button);
        const float px = d * 0.09f, py = d * 0.16f, unit = d * 0.15f;
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col)
                if (glyph[row] & (1 << (4 - col)))
                    Draw::Rect(x + px + col * unit, y + py + row * unit,
                               x + px + (col + 1) * unit,
                               y + py + (row + 1) * unit, 0xFFFFFFFF);
        (void)s;
    }

    void DrawUi(const char* text, float x, float y, float scale, DWORD color,
                xfui::FontWeight weight = xfui::WeightRegular)
    {
        const float px = m_uiX + x * m_uiScale;
        const float py = m_uiY + y * m_uiScale;
        if (m_ui.Ready() && !g_safeMode)
        {
            const int size = (int)(scale >= 2.0f ? theme::kHeading : theme::kRowTitle);
            m_ui.Text(text, px, py, (int)(size * m_uiScale), weight, color, true);
        }
        else
        {
            DrawText(text, px, py, scale * m_uiScale, color);
        }
    }

    // P0 T3: known-colour test texture in both formats the UI might use.
    static IDirect3DTexture9* MakeTestTexture(IDirect3DDevice9* dev,
                                              D3DFORMAT format)
    {
        IDirect3DTexture9* tex = NULL;
        if (FAILED(dev->CreateTexture(64, 64, 1, 0, format,
                                      0 /*D3DPOOL_DEFAULT*/, &tex, NULL)))
            return NULL;
        D3DLOCKED_RECT lr;
        tex->BlockUntilNotBusy();   // FFPlayer.cpp:1148
        if (SUCCEEDED(tex->LockRect(0, &lr, NULL, 0)))
        {
            for (int y = 0; y < 64; ++y)
            {
                DWORD* row = (DWORD*)((unsigned char*)lr.pBits + y * lr.Pitch);
                for (int x = 0; x < 64; ++x)
                {
                    // Four known quadrants: red, green, blue, white.
                    DWORD c = (x < 32 && y < 32) ? 0xFFFF0000 :
                              (x >= 32 && y < 32) ? 0xFF00FF00 :
                              (x < 32 && y >= 32) ? 0xFF0000FF : 0xFFFFFFFF;
                    // GPUENDIAN_8IN32: reverse bytes of the ARGB DWORD.
                    row[x] = ((c & 255) << 24) | ((c & 0xFF00) << 8) |
                             ((c >> 8) & 0xFF00) | ((c >> 24) & 255);
                }
            }
            tex->UnlockRect(0);
        }
        return tex;
    }

    static IDirect3DTexture9* MakeL8TestTexture(IDirect3DDevice9* dev)
    {
        IDirect3DTexture9* tex = NULL;
        if (FAILED(dev->CreateTexture(64, 64, 1, 0, D3DFMT_LIN_L8, 0, &tex, NULL)))
            return NULL;
        tex->BlockUntilNotBusy();
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(tex->LockRect(0, &lr, NULL, 0)))
        {
            for (int y = 0; y < 64; ++y)
            {
                unsigned char* row = (unsigned char*)lr.pBits + y * lr.Pitch;
                for (int x = 0; x < 64; ++x)
                    row[x] = (unsigned char)(((x / 8) + (y / 8)) % 2 ? 255 : 32);
            }
            tex->UnlockRect(0);
        }
        return tex;
    }

    void DrawPattern(int n)
    {
        if (!m_ui.Ready()) return;
        const float sw = (float)m_d3dpp.BackBufferWidth;
        const float sh = (float)m_d3dpp.BackBufferHeight;
        if (n == 1)
        {
            for (int y = 0; y < 6; ++y)
                for (int x = 0; x < 8; ++x)
                    Draw::Rect(x * sw / 8.0f, y * sh / 6.0f,
                               (x + 1) * sw / 8.0f, (y + 1) * sh / 6.0f,
                               0xFF000000 | (DWORD)(x * 32) |
                               ((DWORD)(y * 42) << 8) | 0x40);
        }
        else if (n == 2)
        {
            for (int i = 0; i < 64; ++i)
            {
                const int r = i * 4, b = 255 - r;
                Draw::Rect(0.0f, i * sh / 64.0f, sw, (i + 1) * sh / 64.0f,
                           0xFF000000 | (DWORD)(r << 16) | (DWORD)b);
            }
        }
        else if (n == 3)
        {
            static IDirect3DTexture9* l8 = NULL;
            if (!l8) l8 = MakeL8TestTexture(m_pd3dDevice);
            if (l8) Draw::Mask(l8, 40, 60, 240, 260, 0xFF00FF00);
            DrawText("L8 CHECKER", 40, 270, 2, 0xFFFFFFFF);
        }
        else if (n == 4)
        {
            const int sizes[4] = { 14, 17, 20, 30 };
            for (int i = 0; i < 4; ++i)
                m_ui.Text("ABC abc 123", 40.0f, 40.0f + i * 70.0f, sizes[i],
                          xfui::WeightRegular, 0xFFFFFFFF, false);
        }
        else if (n == 5)
        {
            IDirect3DTexture9* tex = NULL;
            if (m_browser && m_browser->libraries.count > 0)
                tex = m_images.Get(m_browser->libraries.ids[0]);
            if (tex) m_ui.Image(tex, 40, 40, 320, 240);
            else DrawText("NO JPEG LOADED", 40, 40, 2, 0xFFFFFFFF);
        }
        else if (n == 6)
        {
            m_ui.RoundRect(40, 40, 400, 200, 8, 0xFF38444F, 0xFF5B6A77, 2);
            m_ui.RoundRect(60, 100, 360, 60, 4, 0xFF4E9A12, 0xFFC8F090, 2);
            m_ui.Gloss(62, 102, 356, 28, 0x38FFFFFF);
        }
        else if (n == 7)
        {
            m_ui.Rect(40, 40, 400, 300, 0xFF38444F);
            m_ui.Gloss(40, 40, 400, 150, 0x38FFFFFF);
            m_ui.Rect(40, 240, 400, 100, 0x806BBF2A);
        }
        else if (n == 8)
        {
            m_ui.Rings(320, 240, 140, 0xFFFFFFFF, GetTickCount());
        }
        else if (n == 9)
        {
            DrawHomeScreen(0xFFFFFFFF, 0xFFFFFF40);
        }
        else if (n == 10)
        {
            Draw::Rect(100, 100, 140, 140, 0xFFFF0000);
            Draw::Rect(200, 100, 240, 104, 0xFF00FF00);
            DrawText("TEST", 100, 160, 4, 0xFFFFFFFF);
        }
    }

    void DrawLegend(float ox, float s)
    {
        if (!m_ui.Ready()) return;
        const float x = ox + theme::kFooterX * 640.0f * s;
        const float y = theme::kFooterY * 480.0f * s;
        const float d = theme::kFooterButtonD * 480.0f * s;
        const unsigned int cols[4] = { 0xFF78BE3C, 0xFFC83C3C, 0xFF3C82D2, 0xFFE6C83C };
        const char* keys[4] = { "A", "B", "X", "Y" };
        const char* labels[4] = { "Select", "Back", "Settings", "Play" };
        float cx = x;
        for (int i = 0; i < 4; ++i)
        {
            m_ui.RoundRect(cx, y, d, d, d * 0.5f, cols[i]);
            m_ui.Text(keys[i], cx + d * 0.28f, y + d * 0.06f, 14, xfui::WeightBold,
                      0xFFFFFFFF, false);
            m_ui.Text(labels[i], cx + d + 6 * s, y + d * 0.06f, theme::kLegend,
                      xfui::WeightRegular, theme::kTextPrimary, false);
            cx += d + 6 * s + m_ui.TextWidth(labels[i], theme::kLegend, xfui::WeightRegular) + 10 * s;
        }
    }

    // Original text-interface path, kept for the NOUI build: no images,
    // textures, panels or icons - just the proven 5x7 bitmap font.
    void DrawTextOnlyScreen(bool items)
    {
        const DWORD white = 0xFFFFFFFF, yellow = 0xFFFFFF40;
        const float ox = m_uiX, oy = m_uiY, s = m_uiScale;
        const int rowStep = 18;          // scale 2 glyphs are 14 px tall; leave a gap
        DrawText(m_status.c_str(), ox + 30 * s, oy + 20 * s, 2 * s, white);
        if (items)
        {
            const jellyfin::Items& listed = g_resumeMode ? g_resumeItems : m_items;
            // Each entry: bullet + text word-wrapped to the safe width,
            // continuation lines indented. The window scrolls so the selected
            // entry is always fully visible.
            const int textX = 50;                     // after the bullet
            const int maxChars = (610 - textX) / 12;  // 12 px per glyph at scale 2
            const int top = 60, bottom = 418, gap = 6;
            std::vector<std::vector<std::string> > wrapped(listed.count);
            for (int i = 0; i < listed.count; ++i)
                WrapText(EntryText(listed, i, g_resumeMode), maxChars, wrapped[i]);
            if (g_itemSelection < g_listTop) g_listTop = g_itemSelection;
            for (;;)
            {
                int h = 0;
                for (int i = g_listTop; i <= g_itemSelection && i < listed.count; ++i)
                    h += (int)wrapped[i].size() * rowStep + gap;
                if (h <= bottom - top || g_listTop >= g_itemSelection) break;
                ++g_listTop;
            }
            int y = top;
            for (int i = g_listTop; i < listed.count; ++i)
            {
                const int h = (int)wrapped[i].size() * rowStep;
                if (y + h > bottom + gap) break;
                const bool sel = i == g_itemSelection;
                const DWORD c = sel ? yellow : white;
                if (sel)
                    DrawText(">", ox + 30 * s, oy + y * s, 2 * s, c);
                else   // square bullet, vertically centred on the first line
                    Draw::Rect(ox + 33 * s, oy + (y + 5) * s, ox + 39 * s,
                               oy + (y + 11) * s, c);
                for (size_t l = 0; l < wrapped[i].size(); ++l)
                    DrawText(wrapped[i][l].c_str(), ox + (textX + (l ? 24 : 0)) * s,
                             oy + (y + (int)l * rowStep) * s, 2 * s, c);
                y += h + gap;
            }
            if (listed.count > 0)
            {
                char counter[32];
                _snprintf(counter, sizeof(counter) - 1, "%d OF %d",
                          g_itemSelection + 1, listed.count);
                counter[sizeof(counter) - 1] = '\0';
                DrawText(counter, ox + (610 - 12 * (int)strlen(counter)) * s,
                         oy + 420 * s, 2 * s, white);
            }
            DrawText("UP/DOWN SELECT  A PLAY  B BACK", ox + 30 * s,
                     oy + 440 * s, 2 * s, yellow);
        }
        else
        {
            const int libs = m_browser ? m_browser->libraries.count : 0;
            for (int i = 0; i <= libs && i < 14; ++i)
            {
                char line[96];
                if (i == 0) _snprintf(line, sizeof(line) - 1, "%s Continue Watching",
                                      g_selection == 0 ? ">" : " ");
                else _snprintf(line, sizeof(line) - 1, "%s %s",
                               g_selection == i ? ">" : " ",
                               m_browser->libraries.names[i - 1]);
                DrawText(line, ox + 30 * s, oy + (60 + i * rowStep) * s,
                         2 * s, g_selection == i ? yellow : white);
            }
            DrawText("UP/DOWN SELECT  A OPEN  BACK+START EXIT", ox + 30 * s,
                     oy + 440 * s, 2 * s, yellow);
        }
    }

    void DrawHomeScreen(DWORD white, DWORD yellow)
    {
#ifdef XF_NOUI
        DrawTextOnlyScreen(false);
        return;
#endif
        if (!m_ui.Ready() || g_safeMode)
        {
            // SAFE MODE: solid quads + the proven 5x7 font only.
            const float W = m_d3dpp.BackBufferWidth * m_uiScale;
            const float H = m_d3dpp.BackBufferHeight * m_uiScale;
            Draw::Rect(m_uiX, m_uiY, m_uiX + W, m_uiY + H * 0.55f, 0xFF59626B);
            Draw::Rect(m_uiX, m_uiY + H * 0.55f, m_uiX + W, m_uiY + H, 0xFF1B2025);
            DrawText("Movies", m_uiX + 25 * m_uiScale, m_uiY + 34 * m_uiScale,
                     2 * m_uiScale, 0xFFAEB9C3);
            DrawText("Recently Added", m_uiX + 25 * m_uiScale, m_uiY + 62 * m_uiScale,
                     2 * m_uiScale, 0xFFC8D0D8);
            DrawText("Continue Watching", m_uiX + 25 * m_uiScale, m_uiY + 94 * m_uiScale,
                     3 * m_uiScale, 0xFFFFFFFF);
            const int count = m_browser ? m_browser->libraries.count : 0;
            const float xs[5] = { 25, 192, 339, 466, 574 };
            const float ws[5] = { 165, 144, 124, 106, 66 };
            const float hs[5] = { 249, 219, 189, 160, 137 };
            for (int i = 0; i < 5 && i < count; ++i)
            {
                const float x = m_uiX + xs[i] * m_uiScale;
                const float y = m_uiY + (245 - hs[i] * 0.5f) * m_uiScale;
                const float w = ws[i] * m_uiScale, h = hs[i] * m_uiScale;
                Draw::Rect(x, y, x + w, y + h, i == g_selection ? 0xFF44535F : 0xFF2E3942);
                Draw::Frame(x, y, x + w, y + h, 2 * m_uiScale,
                            i == g_selection ? 0xFF6BBF2A : 0xFF5B6A77);
                char name[32];
                _snprintf(name, sizeof(name) - 1, "%.16s", m_browser->libraries.names[i]);
                DrawText(name, x + 8 * m_uiScale, y + 12 * m_uiScale,
                         2 * m_uiScale, 0xFFFFFFFF);
                if (i == 0)
                {
                    Draw::Rect(x + 10 * m_uiScale, y + h - 20 * m_uiScale,
                               x + w - 10 * m_uiScale, y + h - 14 * m_uiScale, 0xFF2E2E2E);
                    Draw::Rect(x + 10 * m_uiScale, y + h - 20 * m_uiScale,
                               x + (w - 20 * m_uiScale) * 0.6f, y + h - 14 * m_uiScale,
                               0xFF6BBF2A);
                }
            }
            char info[128];
            _snprintf(info, sizeof(info) - 1, "%d of %d | %s | Library",
                      g_selection + 1, count,
                      count > 0 ? m_browser->libraries.names[g_selection] : "");
            DrawText(info, m_uiX + 25 * m_uiScale, m_uiY + 392 * m_uiScale,
                     2 * m_uiScale, 0xFFAEB9C3);
            DrawButtonIcon('A', m_uiX + 26 * m_uiScale, m_uiY + 442 * m_uiScale,
                           18 * m_uiScale, 0xFF78BE3C);
            DrawButtonIcon('B', m_uiX + 150 * m_uiScale, m_uiY + 442 * m_uiScale,
                           18 * m_uiScale, 0xFFC83C3C);
            DrawButtonIcon('Y', m_uiX + 280 * m_uiScale, m_uiY + 442 * m_uiScale,
                           18 * m_uiScale, 0xFFE6C83C);
            DrawText("Select", m_uiX + 48 * m_uiScale, m_uiY + 446 * m_uiScale,
                     2 * m_uiScale, 0xFFFFFFFF);
            DrawText("Back", m_uiX + 172 * m_uiScale, m_uiY + 446 * m_uiScale,
                     2 * m_uiScale, 0xFFFFFFFF);
            DrawText("Play", m_uiX + 302 * m_uiScale, m_uiY + 446 * m_uiScale,
                     2 * m_uiScale, 0xFFFFFFFF);
            return;
        }
        const float ox = m_uiX, s = m_uiScale;
        m_ui.Text("Movies", ox + theme::kHomeStackX * 640.0f * s,
                  ox * 0.0f + theme::kHomeMoviesY * 480.0f * s, 14,
                  xfui::WeightLight, theme::kTextDisabled, false);
        m_ui.Text("Recently Added", ox + theme::kHomeStackX * 640.0f * s,
                  theme::kHomeRecentY * 480.0f * s, theme::kPanelTitle,
                  xfui::WeightLight, theme::kTextSecondary, false);
        m_ui.Text("Continue Watching", ox + theme::kHomeStackX * 640.0f * s,
                  theme::kHomeContinueY * 480.0f * s, theme::kHeading,
                  xfui::WeightBold, theme::kTextPrimary, true);
        const char* version = "XENONFIN v0.1";
        const float vw = m_ui.TextWidth(version, 18, xfui::WeightBold);
        m_ui.Text(version, ox + 640.0f * s - vw - 26.0f * s,
                  theme::kVersionY * 480.0f * s, 18, xfui::WeightBold,
                  theme::kTextPrimary, true);
        const float cy = theme::kCarouselCenterY * 480.0f * s;
        const int count = m_browser ? m_browser->libraries.count : 0;
        for (int i = 0; i < 5 && i < count; ++i)
        {
            const float cx = ox + theme::kCardX0 * 640.0f * s + i * 4.0f * s;
            const float cw = (i == 0 ? theme::kCardW0 : i == 1 ? theme::kCardW1 :
                              i == 2 ? theme::kCardW2 : i == 3 ? theme::kCardW3 :
                                       theme::kCardW4) * 640.0f * s;
            const float ch = (i == 0 ? theme::kCardH0 : i == 1 ? theme::kCardH1 :
                              i == 2 ? theme::kCardH2 : i == 3 ? theme::kCardH3 :
                                       theme::kCardH4) * 480.0f * s;
            const float top = cy - ch * 0.5f;
            const char* id = m_browser->libraries.ids[i];
            IDirect3DTexture9* tex = m_images.Get(id);
            if (tex) m_ui.Image(tex, cx, top, cw, ch,
                                i == g_selection ? 0xFFFFFFFF : 0xFFB0B0B0);
            else m_ui.RoundRect(cx, top, cw, ch, theme::kCardRadius * 480.0f * s,
                                i == 0 ? 0xFF962028 : 0xFF44535F);
            m_ui.RoundRect(cx, top, cw, ch, theme::kCardRadius * 480.0f * s,
                           0, i == g_selection ? theme::kBarFill : theme::kPanelBorder,
                           i == g_selection ? 2.0f * s : 1.0f * s);
            m_ui.Text(m_browser->libraries.names[i], cx + 8 * s, top + 10 * s,
                      17, xfui::WeightBold, 0xFFFFFFFF, true);
            if (i <= 2)
            {
                const float ph = theme::kCardProgressH * 480.0f * s;
                const float ins = theme::kCardProgressInset * 640.0f * s;
                m_ui.RoundRect(cx + ins, top + ch - ph - 6 * s, cw - 2 * ins, ph,
                               ph * 0.5f, theme::kBarTrack);
                m_ui.RoundRect(cx + ins, top + ch - ph - 6 * s,
                               (cw - 2 * ins) * ((3 - i) / 4.0f), ph, ph * 0.5f,
                               theme::kBarFill);
            }
        }
        char info[128];
        _snprintf(info, sizeof(info) - 1, "%d of %d | %s | All libraries",
                  g_selection + 1, count,
                  count > 0 ? m_browser->libraries.names[g_selection] : "");
        m_ui.Text(info, ox + theme::kHeaderX * 640.0f * s,
                  theme::kHomeInfoY * 480.0f * s, theme::kInfo,
                  xfui::WeightRegular, theme::kTextSecondary, false);
        DrawLegend(ox, s);
        m_ui.Rings(ox + theme::kSphereX * 640.0f * s + 22.0f * s,
                   theme::kSphereY * 480.0f * s + 36.0f * s,
                   40.0f * s, 0x50FFFFFF, GetTickCount());
    }

    void DrawItemScreen(DWORD white, DWORD yellow)
    {
#ifdef XF_NOUI
        DrawTextOnlyScreen(true);
        return;
#endif
        if (!m_ui.Ready() || g_safeMode)
        {
            // SAFE MODE two-panel list: solid quads + 5x7 font.
            const float H = m_d3dpp.BackBufferHeight * m_uiScale;
            const float W = m_d3dpp.BackBufferWidth * m_uiScale;
            Draw::Rect(m_uiX, m_uiY, m_uiX + W, m_uiY + H * 0.55f, 0xFF59626B);
            Draw::Rect(m_uiX, m_uiY + H * 0.55f, m_uiX + W, m_uiY + H, 0xFF1B2025);
            DrawText("Browse", m_uiX + 60 * m_uiScale, m_uiY + 34 * m_uiScale,
                     3 * m_uiScale, 0xFFFFFFFF);
            Draw::Rect(m_uiX + 58 * m_uiScale, m_uiY + 66 * m_uiScale,
                       m_uiX + 480 * m_uiScale, m_uiY + 400 * m_uiScale, 0xD938444F);
            Draw::Frame(m_uiX + 58 * m_uiScale, m_uiY + 66 * m_uiScale,
                        m_uiX + 480 * m_uiScale, m_uiY + 400 * m_uiScale,
                        2 * m_uiScale, 0xFF5B6A77);
            DrawText("Items", m_uiX + 70 * m_uiScale, m_uiY + 72 * m_uiScale,
                     2 * m_uiScale, 0xFFFFFFFF);
            for (int i = 0; i < m_items.count && i < 5; ++i)
            {
                const float y = m_uiY + (110 + i * 52) * m_uiScale;
                if (i == g_itemSelection)
                    Draw::Rect(m_uiX + 66 * m_uiScale, y, m_uiX + 472 * m_uiScale,
                               y + 48 * m_uiScale, 0xFF4E9A12);
                Draw::Rect(m_uiX + 72 * m_uiScale, y + 4 * m_uiScale,
                           m_uiX + 112 * m_uiScale, y + 44 * m_uiScale, 0xFF2E3942);
                char line[64];
                _snprintf(line, sizeof(line) - 1, "%.18s", m_items.names[i]);
                DrawText(line, m_uiX + 120 * m_uiScale, y + 8 * m_uiScale,
                         2 * m_uiScale, i == g_itemSelection ? 0xFFFFFFFF : 0xFFAEB9C3);
                DrawText(m_items.types[i], m_uiX + 120 * m_uiScale,
                         y + 28 * m_uiScale, 2 * m_uiScale, 0xFF7C8791);
            }
            Draw::Rect(m_uiX + 372 * m_uiScale, m_uiY + 92 * m_uiScale,
                       m_uiX + 590 * m_uiScale, m_uiY + 374 * m_uiScale, 0xC838444F);
            Draw::Frame(m_uiX + 372 * m_uiScale, m_uiY + 92 * m_uiScale,
                        m_uiX + 590 * m_uiScale, m_uiY + 374 * m_uiScale,
                        2 * m_uiScale, 0xFF5B6A77);
            DrawText("Details", m_uiX + 384 * m_uiScale, m_uiY + 100 * m_uiScale,
                     2 * m_uiScale, 0xFFFFFFFF);
            if (m_items.count > 0)
            {
                char name[32];
                _snprintf(name, sizeof(name) - 1, "%.14s", m_items.names[g_itemSelection]);
                DrawText(name, m_uiX + 384 * m_uiScale, m_uiY + 140 * m_uiScale,
                         2 * m_uiScale, 0xFFFFFFFF);
                DrawText(m_items.types[g_itemSelection], m_uiX + 384 * m_uiScale,
                         m_uiY + 166 * m_uiScale, 2 * m_uiScale, 0xFFAEB9C3);
                DrawText("A Open  Y Play", m_uiX + 384 * m_uiScale,
                         m_uiY + 200 * m_uiScale, 2 * m_uiScale, 0xFFFFFFFF);
            }
            DrawButtonIcon('A', m_uiX + 26 * m_uiScale, m_uiY + 442 * m_uiScale,
                           18 * m_uiScale, 0xFF78BE3C);
            DrawButtonIcon('B', m_uiX + 150 * m_uiScale, m_uiY + 442 * m_uiScale,
                           18 * m_uiScale, 0xFFC83C3C);
            DrawButtonIcon('Y', m_uiX + 280 * m_uiScale, m_uiY + 442 * m_uiScale,
                           18 * m_uiScale, 0xFFE6C83C);
            DrawText("Select", m_uiX + 48 * m_uiScale, m_uiY + 446 * m_uiScale,
                     2 * m_uiScale, 0xFFFFFFFF);
            DrawText("Back", m_uiX + 172 * m_uiScale, m_uiY + 446 * m_uiScale,
                     2 * m_uiScale, 0xFFFFFFFF);
            DrawText("Play", m_uiX + 302 * m_uiScale, m_uiY + 446 * m_uiScale,
                     2 * m_uiScale, 0xFFFFFFFF);
            return;
        }
        const float ox = m_uiX, s = m_uiScale;
        m_ui.Text(m_status == "ITEMS" ? "Browse" : m_status.c_str(),
                  ox + theme::kHeadingX * 640.0f * s,
                  theme::kHeadingY * 480.0f * s, theme::kHeading,
                  xfui::WeightLight, theme::kTextPrimary, true);
        const float lx = ox + theme::kPanelLeftX * 480.0f * s;
        const float ly = theme::kPanelLeftY * 480.0f * s;
        const float lw = theme::kPanelLeftW * 640.0f * s;
        const float lh = theme::kPanelLeftH * 480.0f * s;
        m_ui.RoundRect(lx + 4 * s, ly + 4 * s, lw, lh, 4 * s, theme::kPanelShadow);
        m_ui.Gradient(lx, ly, lw, lh, theme::kPanelTop, theme::kPanelBottom);
        m_ui.RoundRect(lx, ly, lw, lh, 4 * s, 0, theme::kPanelBorder, s);
        m_ui.Text("Items", lx + 12 * s, ly + 10 * s, theme::kPanelTitle,
                  xfui::WeightRegular, theme::kTextPrimary, true);
        const float rh = theme::kPanelRowH * 480.0f * s;
        for (int i = 0; i < m_items.count && i < 5; ++i)
        {
            const float ry = ly + 40 * s + i * rh;
            if (i == g_itemSelection)
            {
                m_ui.RoundRect(lx + 8 * s, ry, lw - 16 * s, rh - 6 * s, 4 * s,
                               theme::kSelectBottom, theme::kSelectEdge, 2 * s);
                m_ui.Gloss(lx + 10 * s, ry + 2 * s, lw - 20 * s, (rh - 10 * s) * 0.5f,
                           theme::kSelectGloss);
            }
            IDirect3DTexture9* tex = m_images.Get(m_items.ids[i]);
            if (tex) m_ui.Image(tex, lx + 12 * s, ry + 4 * s, 40 * s, rh - 14 * s);
            else m_ui.RoundRect(lx + 12 * s, ry + 4 * s, 40 * s, rh - 14 * s,
                                3 * s, theme::kPanelBorder);
            const DWORD tc = i == g_itemSelection ? theme::kTextPrimary : theme::kTextSecondary;
            m_ui.Text(m_items.names[i], lx + 60 * s, ry + 10 * s, theme::kRowTitle,
                      xfui::WeightRegular, tc, false);
            m_ui.Text(m_items.types[i], lx + 60 * s, ry + 34 * s, theme::kRowSubtitle,
                      xfui::WeightLight, theme::kTextSecondary, false);
        }
        const float rx = ox + theme::kPanelRightX * 480.0f * s;
        const float ry = theme::kPanelRightY * 480.0f * s;
        const float rw = theme::kPanelRightW * 640.0f * s;
        const float rph = theme::kPanelRightH * 480.0f * s;
        m_ui.RoundRect(rx + 4 * s, ry + 4 * s, rw, rph, 4 * s, theme::kPanelShadow);
        m_ui.Gradient(rx, ry, rw, rph, theme::kPanelTop, theme::kPanelBottom);
        m_ui.RoundRect(rx, ry, rw, rph, 4 * s, 0, theme::kPanelBorder, s);
        m_ui.Text("Details", rx + 12 * s, ry + 10 * s, theme::kPanelTitle,
                  xfui::WeightRegular, theme::kTextPrimary, true);
        if (m_items.count > 0)
        {
            const int i = g_itemSelection;
            IDirect3DTexture9* tex = m_images.Get(m_items.ids[i]);
            if (tex) m_ui.Image(tex, rx + 12 * s, ry + 40 * s, 96 * s, 120 * s);
            else m_ui.RoundRect(rx + 12 * s, ry + 40 * s, 96 * s, 120 * s, 4 * s,
                                theme::kPanelBorder);
            m_ui.Text(m_items.names[i], rx + 118 * s, ry + 44 * s, theme::kRowTitle,
                      xfui::WeightBold, theme::kTextPrimary, false);
            m_ui.Text(m_items.types[i], rx + 118 * s, ry + 68 * s, theme::kRowSubtitle,
                      xfui::WeightLight, theme::kTextSecondary, false);
            m_ui.Text("A Open   Y Play", rx + 118 * s, ry + 96 * s,
                      theme::kRowSubtitle, xfui::WeightRegular, theme::kTextPrimary, false);
        }
        char page[32];
        _snprintf(page, sizeof(page) - 1, "%d of %d", g_itemSelection + 1, m_items.count);
        m_ui.Text(page, ox + theme::kHeaderX * 640.0f * s,
                  theme::kPageY * 480.0f * s, theme::kRowSubtitle,
                  xfui::WeightLight, theme::kTextSecondary, false);
        DrawLegend(ox, s);
        m_ui.Rings(ox + theme::kSphereX * 640.0f * s + 22.0f * s,
                   theme::kSphereY * 480.0f * s + 36.0f * s,
                   40.0f * s, 0x50FFFFFF, GetTickCount());
    }

    // The menu layer and the video layer never draw together.
    static std::string Utf8(const std::wstring& w)
    {
        std::string s;
        for (size_t i = 0; i < w.size(); ++i)
        {
            const unsigned c = w[i];
            if (c < 0x80) s += (char)c;
            else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 63)); }
            else { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 63)); s += (char)(0x80 | (c & 63)); }
        }
        return s;
    }

    // jellyfin.ini (server/username/password, config_text.cpp:236,247,257).
    bool SignInFromIni(const char*& code, std::string& reason)
    {
        config_text::JellyfinFields parsed;
        const char* ini = "game:\\jellyfin.ini";
        HANDLE f = CreateFileA(ini, GENERIC_READ, FILE_SHARE_READ, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) { code = "NO JELLYFIN.INI"; return false; }
        char text[8192];
        DWORD read = 0;
        memset(text, 0, sizeof(text));
        ReadFile(f, text, sizeof(text) - 1, &read, NULL);
        CloseHandle(f);
        text[read] = '\0';
        char error[160];
        const bool parsedOk = config_text::ParseJellyfin(text, parsed, error, sizeof(error));
        if (parsed.server[0]) m_serverUrl = parsed.server;   // the checks for missing fields come last
        if (!parsedOk) { code = "BAD JELLYFIN.INI"; return false; }
        jellyfin::Config config;
        memset(&config, 0, sizeof(config));
        strcpy_s(config.server, sizeof(config.server), parsed.server);
        strcpy_s(config.username, sizeof(config.username), parsed.username);
        strcpy_s(config.password, sizeof(config.password), parsed.password);
        config.connectTimeoutMs = parsed.connectTimeoutMs;
        if (!jellyfin::ParseServerUrl(config.server, config, error, sizeof(error)))
        { code = "BAD SERVER URL"; reason = "The server address in jellyfin.ini is not valid."; return false; }
        m_browser->config = config;
        if (!m_browser->Authenticate())
        {
            code = "LOGIN FAILED";
            reason = "Couldn't sign in with the account in jellyfin.ini.";
            m_browser->config.password[0] = '\0';
            return false;
        }
        return true;
    }

    // auth.ini (jellyfin360 AuthStore, Config.cpp): the token from a
    // login-page sign-in, checked with GET /Users/Me (JellyfinAuth::CheckToken).
    bool SignInFromToken(const char*& code, std::string& reason)
    {
        AuthStore store;
        if (!store.Load("game:\\auth.ini") || store.token.empty() || store.server.empty()) return false;
        JellyfinAuth::Session s;
        bool invalid = false;
        std::string err;
        if (!JellyfinAuth::CheckToken(store.server, jellyfin::DeviceId(), store.token, s, invalid, err))
        {
            code = "TOKEN FAILED";
            m_serverUrl = store.server;
            reason = invalid ? "You were signed out. Please sign in again." : "Couldn't connect to the server. " + err;
            Log::Write("SIGN IN token: %s", err.c_str());
            return false;
        }
        Log::Write("SIGN IN token ok user='%s'", Utf8(s.username).c_str());
        return ApplySession(store.server, s.token, s.userId, Utf8(s.username), false) != NULL;
    }

    // A login-page or token sign-in: the session for the old menus, the
    // client for the shell, and auth.ini so the next launch skips the login.
    Jellyfin::Client* ApplySession(const std::string& server, const std::string& token,
                                   const std::string& userId, const std::string& userName, bool save)
    {
        jellyfin::Session& s = m_browser->session;
        if (token.size() >= sizeof(s.accessToken) || userId.size() >= sizeof(s.userId)) return NULL;
        strcpy_s(s.accessToken, sizeof(s.accessToken), token.c_str());
        strcpy_s(s.userId, sizeof(s.userId), userId.c_str());
        strncpy_s(s.userName, sizeof(s.userName), userName.c_str(), _TRUNCATE);
        char error[160];
        if (server.size() < sizeof(m_browser->config.server))
        {
            strcpy_s(m_browser->config.server, sizeof(m_browser->config.server), server.c_str());
            jellyfin::ParseServerUrl(m_browser->config.server, m_browser->config, error, sizeof(error));
        }
        m_serverUrl = server;
        m_api = new Jellyfin::Client(server, token, jellyfin::DeviceId(), userId);
        if (save)
        {
            AuthStore store;
            store.deviceId = jellyfin::DeviceId();
            store.server = server;
            store.token = token;
            store.userId = userId;
            store.username = userName;
            Log::Write("SIGN IN saved auth.ini=%d", store.Save("game:\\auth.ini") ? 1 : 0);
        }
        return m_api;
    }

    bool MenuLayerVisible() const { return !g_inPlayback; }
#ifndef XF_NOUI
    bool ShellOn() { return m_shell.Ready() && (m_api != NULL || m_shell.LoginActive()); }
#endif

    virtual HRESULT Render()
    {
        // Two exclusive layers: the menu/browse UI, or the video. While a
        // video is playing the menu is never drawn; the frame starts black so
        // letterbox bars never show an old menu frame. When playback stops,
        // g_inPlayback goes false and the menu layer draws again. Keep this
        // split for the full UI build (U1-U10): menu drawing goes under
        // MenuLayerVisible() only.
        if (g_inPlayback)
        {
            m_pd3dDevice->Clear(0, NULL, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
            D3DRECT full = { 0, 0, (LONG)m_d3dpp.BackBufferWidth,
                            (LONG)m_d3dpp.BackBufferHeight };
            m_player.RenderFrame(full);
        }
        else
        {
            m_pd3dDevice->Clear(0, NULL, D3DCLEAR_TARGET, 0xFF080C18, 1.0f, 0);
        }
        if (FAILED(m_pd3dDevice->BeginScene())) return S_OK;
        if (g_testPattern > 0)
        {
            DrawPattern(g_testPattern);
            m_pd3dDevice->EndScene();
            if (!g_pendingShot.empty())
            {
                xfshot::Capture(m_pd3dDevice, (int)m_d3dpp.BackBufferWidth,
                                (int)m_d3dpp.BackBufferHeight,
                                g_pendingShot.c_str(), g_shotSwap);
                g_pendingShot.clear();
            }
            m_pd3dDevice->Present(NULL, NULL, NULL, NULL);
            return S_OK;
        }
#ifndef XF_NOUI
        const bool shell = ShellOn();
        const DWORD drawStart = GetTickCount();
        if (shell && MenuLayerVisible())
        {
            m_shell.Render(GetTickCount());
            if (g_settings)
            {
                gfx::Rect(0, 0, 640, 480, 0xC0000000);
                DrawUi("SETTINGS - STREAM QUALITY", 40, 100, 2, 0xFFFFFF40);
                for (int i = 0; i < 4; ++i)
                    DrawUi(kPresetName[i], 60, 130 + i * 12, 1,
                           i == g_settingSelection ? 0xFFFFFF40 : 0xFFFFFFFF);
                DrawUi("UP/DOWN SELECT  A SAVE  X BACK", 40, 230, 1, 0xFFFFFFFF);
            }
        }
        else if (shell && g_inPlayback && m_shell.MusicActive())
        {
            nxe::PlayState ps;
            ps.position = PlayPosition();
            ps.duration = m_player.Duration() > 0 ? m_player.Duration() : m_media.duration;
            ps.paused = m_player.IsPaused();
            ps.loading = !g_shownSinceOpen || m_player.IsBuffering();
            ps.pendingSeek = 0;
            m_shell.RenderMusic(ps, GetTickCount());
        }
        else if (shell && g_inPlayback)
        {
            nxe::PlayState ps;
            ps.position = PlayPosition();
            ps.duration = m_player.Duration() > 0 ? m_player.Duration() : m_media.duration;
            ps.paused = m_player.IsPaused();
            ps.loading = !g_shownSinceOpen || m_player.IsBuffering();
            ps.pendingSeek = g_pendingSeek;
            m_shell.RenderPlaybackBar(ps, GetTickCount());
            if (g_playerText)
            {
                char line[160];
                FFPlayer::Stats st;
                m_player.GetStats(st);
                _snprintf(line, sizeof(line) - 1, "POS %.1f / %.1f DEC %ld SHWN %ld DROP %ld Q %d/%d",
                          m_player.Position(), m_player.Duration(), st.decoded, st.shown,
                          st.dropped, st.videoPackets, st.audioPackets);
                line[sizeof(line) - 1] = '\0';
                DrawUi(line, 40, 40, 1, 0xFFFFFFFF);
            }
        }
        if (shell)
        {
            m_pd3dDevice->EndScene();
            g_prof.draw = GetTickCount() - drawStart;
            if (!g_pendingShot.empty())
            {
                xfshot::Capture(m_pd3dDevice, (int)m_d3dpp.BackBufferWidth,
                                (int)m_d3dpp.BackBufferHeight,
                                g_pendingShot.c_str(), g_shotSwap);
                g_pendingShot.clear();
            }
            const DWORD presentStart = GetTickCount();
            m_pd3dDevice->Present(NULL, NULL, NULL, NULL);
            g_prof.present = GetTickCount() - presentStart;
            return S_OK;
        }
#endif
        if (MenuLayerVisible() && m_ui.Ready())
        {
            const float sw = (float)m_d3dpp.BackBufferWidth;
            const float sh = (float)m_d3dpp.BackBufferHeight;
            m_ui.Gradient(0.0f, 0.0f, sw, sh * theme::kBgFloorStart,
                          theme::kBgTop, theme::kBgBottom);
            m_ui.Gradient(0.0f, sh * theme::kBgFloorStart, sw,
                          sh * (theme::kBgFloorEnd - theme::kBgFloorStart),
                          theme::kBgBottom, theme::kBgFloor);
        }
        const DWORD white = 0xFFFFFFFF, yellow = 0xFFFFFF40;
        if (MenuLayerVisible())
        {
            DrawUi("XENONFIN", 40, 36, 2, white);
            DrawUi("LIBRARIES", 40, 60, 1, yellow);
        }
        if (g_settings)
        {
            DrawUi("SETTINGS - STREAM QUALITY", 40, 100, 2, yellow);
            for (int i = 0; i < 4; ++i)
                DrawUi(kPresetName[i], 60, 130 + i * 12, 1,
                       i == g_settingSelection ? yellow : white);
            DrawUi("UP/DOWN SELECT  A SAVE  X BACK", 40, 230, 1, white);
        }
        else if (g_resumePrompt)
        {
            DrawUi("RESUME?", 40, 100, 2, yellow);
            char line[128];
            _snprintf(line, sizeof(line) - 1, "RESUME AT %.0f S",
                      m_media.viewOffset);
            DrawUi(line, 40, 130, 1, white);
            DrawUi("A RESUME  B START OVER", 40, 150, 1, yellow);
        }
        else if (g_inPlayback)
        {
            if (!g_shownSinceOpen)
                DrawUi("LOADING...", 40, 220, 2, white);   // black screen until the first frame
            if (!g_playerText) { /* no text at all on the player */ }
            else if (g_overlay)
            {
                char line[160];
                _snprintf(line, sizeof(line) - 1, "POS %.1f / %.1f",
                          m_player.Position(), m_player.Duration());
                DrawUi(line, 40, 80, 1, white);
                const std::string info = Narrow(m_player.MediaInfo());
                DrawUi(info.c_str(), 40, 94, 1, white);
                FFPlayer::Stats st;
                m_player.GetStats(st);
                _snprintf(line, sizeof(line) - 1,
                          "DEC %ld SHWN %ld DROP %ld Q %d/%d",
                          st.decoded, st.shown, st.dropped,
                          st.videoPackets, st.audioPackets);
                DrawUi(line, 40, 108, 1, white);
            }
            if (g_playerText)
            {
                if (m_player.IsSkipping())
                    DrawUi("SEEKING...", 40, 120, 2, yellow);
                DrawUi("A PAUSE  L/R SEEK +/-30  Y DISPLAY  X TEXT  B STOP",
                       40, 440, 1, yellow);
            }
        }
        else
        {
            if (g_browsingItems) DrawItemScreen(white, yellow);
            else DrawHomeScreen(white, yellow);
        }
        m_pd3dDevice->EndScene();
        if (!g_pendingShot.empty())
        {
            xfshot::Capture(m_pd3dDevice, (int)m_d3dpp.BackBufferWidth,
                            (int)m_d3dpp.BackBufferHeight,
                            g_pendingShot.c_str(), g_shotSwap);
            g_pendingShot.clear();
        }
        m_pd3dDevice->Present(NULL, NULL, NULL, NULL);
        return S_OK;
    }

private:
#ifndef XF_NOUI
    nxe::Shell m_shell;
#endif
    xfui::UiRenderer m_ui;
    xf::ImageCache m_images;
    FFPlayer m_player;
    jellyfin::Client* m_browser;
    Jellyfin::Client* m_api;
    Jellyfin::Media m_media;
    DWORD m_progressTick;
    jellyfin::Items m_items;
    std::string m_parentId;
    std::string m_playSessionId;
    std::string m_currentItem;
    std::vector<std::string> m_parentStack;
    std::string m_status;
    std::string m_serverUrl;     // current or last server, for the login page
    D3DRECT m_content;
    float m_uiScale, m_uiX, m_uiY;
    bool m_real4by3;
};

// Separate function: __try cannot live in a function with C++ destructors.
static void RunGuarded(XenonFinApp& app)
{
    __try
    {
        app.Run();
    }
    __except (Guard_Filter(GetExceptionCode(), GetExceptionInformation(),
                           "main"))
    {
    }
}

extern "C" void XfLog(const char* text)
{
    Log::Write("%s", text);
}

int __cdecl main()
{
    Log::Open("game:\\xenonfin.log");
    Log::Write("XenonFin merged app starting");
    Guard_Start();
    XenonFinApp app;
    // Ask for the console's reported 4:3 PAL-60 mode; Initialize then queries
    // the ACTUAL backbuffer and draws with that, so a 16:9 fallback is safe.
    app.m_d3dpp.BackBufferWidth = 640;
    app.m_d3dpp.BackBufferHeight = 480;
    app.m_d3dpp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    RunGuarded(app);
    return 0;
}
