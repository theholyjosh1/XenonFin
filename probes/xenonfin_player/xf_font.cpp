// xf_font.cpp - see xf_font.h. The pack is little-endian on disk and is read
// byte by byte (the 360 is big-endian), never by casting structs.
#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include "xf_font.h"
#include "gfx.h"
#include "Log.h"

namespace xf
{
    namespace
    {
        struct Reader
        {
            const unsigned char* p;
            const unsigned char* end;
            bool ok;
            int U8() { if (p + 1 > end) { ok = false; return 0; } return *p++; }
            int U16() { int a = U8(); int b = U8(); return a | (b << 8); }
            int S16() { int v = U16(); return v >= 32768 ? v - 65536 : v; }
            int S8() { int v = U8(); return v >= 128 ? v - 256 : v; }
            unsigned U32() { unsigned a = (unsigned)U16(); unsigned b = (unsigned)U16(); return a | (b << 16); }
        };
        bool ByCp(const int& a, const int& b) { return a < b; }
    }

    Fonts::Fonts() {}
    Fonts::~Fonts()
    {
        for (size_t i = 0; i < m_fonts.size(); ++i) gfx::Release(m_fonts[i].tex);
    }

    bool Fonts::Load(const char* path)
    {
        HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) { Log::Write("FONT missing %s", path); return false; }
        const DWORD size = GetFileSize(f, NULL);
        unsigned char* data = (unsigned char*)malloc(size);
        DWORD read = 0;
        const BOOL ok = data && ReadFile(f, data, size, &read, NULL) && read == size;
        CloseHandle(f);
        if (!ok || size < 8 || memcmp(data, "XFP1", 4) != 0)
        { Log::Write("FONT bad pack %s", path); free(data); return false; }
        Reader r = { data + 4, data + size, true };
        const unsigned count = r.U32();
        for (unsigned i = 0; i < count && r.ok; ++i)
        {
            Font font;
            font.weight = r.U8();
            font.size = r.U8();
            font.ascent = r.S16();
            font.descent = r.S16();
            font.lineHeight = r.S16();
            const int glyphs = r.U16(), kerns = r.U16();
            font.atlasW = r.U16();
            font.atlasH = r.U16();
            font.glyphs.resize(glyphs);
            for (int g = 0; g < glyphs; ++g)
            {
                Glyph& gl = font.glyphs[g];
                gl.cp = (unsigned short)r.U16();
                gl.x = (unsigned short)r.U16();
                gl.y = (unsigned short)r.U16();
                gl.w = (unsigned char)r.U8();
                gl.h = (unsigned char)r.U8();
                gl.xoff = (signed char)r.S8();
                gl.yoff = (signed char)r.S8();
                gl.adv = r.S16() / 16.0f;
            }
            font.kerns.resize(kerns);
            for (int k = 0; k < kerns; ++k)
            {
                const unsigned a = (unsigned)r.U16(), b = (unsigned)r.U16();
                font.kerns[k].pair = (a << 16) | b;
                font.kerns[k].adj = r.S16() / 16.0f;
            }
            const int bytes = font.atlasW * font.atlasH;
            if (r.p + bytes > r.end) { r.ok = false; break; }
            font.tex = gfx::CreateL8(font.atlasW, font.atlasH, r.p);
            r.p += bytes;
            if (!font.tex) { r.ok = false; break; }
            m_fonts.push_back(font);
        }
        free(data);
        // Glyph and kern tables are written in code-point order by the baker;
        // kerns are emitted as (left, right) nested loops, i.e. sorted too.
        const char* slash = strrchr(path, '\\');
        m_name = slash ? slash + 1 : path;
        Log::Write("FONT %s: %u fonts ok=%d", m_name.c_str(), (unsigned)m_fonts.size(), r.ok ? 1 : 0);
        return r.ok && !m_fonts.empty();
    }

    const Fonts::Font* Fonts::Pick(float size, Weight w, float& scale) const
    {
        const Font* best = NULL;
        const Font* largest = NULL;
        for (size_t i = 0; i < m_fonts.size(); ++i)
        {
            const Font& f = m_fonts[i];
            if (f.weight != (int)w) continue;
            if (!largest || f.size > largest->size) largest = &f;
            if (f.size + 0.01f >= size && (!best || f.size < best->size)) best = &f;
        }
        if (!best) best = largest;
        scale = best ? size / (float)best->size : 1.0f;
        return best;
    }

    const Fonts::Glyph* Fonts::Find(const Font& f, unsigned cp) const
    {
        int lo = 0, hi = (int)f.glyphs.size() - 1;
        while (lo <= hi)
        {
            const int mid = (lo + hi) / 2;
            const unsigned c = f.glyphs[mid].cp;
            if (c == cp) return &f.glyphs[mid];
            if (c < cp) lo = mid + 1; else hi = mid - 1;
        }
        return NULL;
    }

    float Fonts::KernOf(const Font& f, unsigned a, unsigned b) const
    {
        const unsigned key = (a << 16) | b;
        int lo = 0, hi = (int)f.kerns.size() - 1;
        while (lo <= hi)
        {
            const int mid = (lo + hi) / 2;
            if (f.kerns[mid].pair == key) return f.kerns[mid].adj;
            if (f.kerns[mid].pair < key) lo = mid + 1; else hi = mid - 1;
        }
        return 0.0f;
    }

    namespace
    {
        // Typographic fallbacks for characters a font may lack.
        unsigned Fallback(unsigned cp)
        {
            switch (cp)
            {
            case 0x2018: case 0x2019: return '\'';
            case 0x201C: case 0x201D: return '"';
            case 0x2013: case 0x2014: return '-';
            case 0x00A0: return ' ';
            default: return '?';
            }
        }
    }

    float Fonts::Measure(const Font& f, const wchar_t* s, int n, float scale) const
    {
        float w = 0;
        unsigned prev = 0;
        for (int i = 0; i < n; ++i)
        {
            unsigned cp = (unsigned)s[i];
            const Glyph* g = Find(f, cp);
            if (!g) { cp = Fallback(cp); g = Find(f, cp); }
            if (!g) continue;
            if (prev) w += KernOf(f, prev, cp);
            w += g->adv;
            prev = cp;
        }
        return w * scale;
    }

    float Fonts::Width(const wchar_t* text, float size, Weight w)
    {
        float scale;
        const Font* f = Pick(size, w, scale);
        return f && text ? Measure(*f, text, (int)wcslen(text), scale) : 0.0f;
    }

    float Fonts::Width(const char* utf8, float size, Weight w)
    { return Width(FromUtf8(utf8).c_str(), size, w); }

    float Fonts::LineHeight(float size, Weight w)
    { float s; const Font* f = Pick(size, w, s); return f ? f->lineHeight * s : size * 1.2f; }

    float Fonts::Ascent(float size, Weight w)
    { float s; const Font* f = Pick(size, w, s); return f ? f->ascent * s : size; }

    float Fonts::Draw(const wchar_t* text, float x, float y, float size, Weight w,
                      DWORD color, float maxWidth, DWORD shadow)
    {
        float scale;
        const Font* f = Pick(size, w, scale);
        if (!f || !text || !*text || (color >> 24) == 0) return 0.0f;
        int n = (int)wcslen(text);
        bool ellipsis = false;
        if (maxWidth > 0 && Measure(*f, text, n, scale) > maxWidth)
        {
            const wchar_t dots[2] = { 0x2026, 0 };
            const float dw = Measure(*f, Find(*f, 0x2026) ? dots : L"...",
                                     Find(*f, 0x2026) ? 1 : 3, scale);
            while (n > 0 && Measure(*f, text, n, scale) + dw > maxWidth) --n;
            while (n > 0 && text[n - 1] == L' ') --n;
            ellipsis = true;
        }
        static gfx::MaskQuad quads[512];
        int q = 0;
        const float invW = 1.0f / f->atlasW, invH = 1.0f / f->atlasH;
        // Snap the pen origin to whole pixels so 1:1 glyphs stay crisp.
        const float px = gfx::Scale();
        const float baseX = floorf(x * px + 0.5f) / px;
        const float base = floorf((y + f->ascent * scale) * px + 0.5f) / px;
        float pen = 0;
        unsigned prev = 0;
        for (int i = 0; i < n + (ellipsis ? 1 : 0) && q < 510; ++i)
        {
            unsigned cp = i < n ? (unsigned)text[i] : 0x2026u;
            const Glyph* g = Find(*f, cp);
            if (!g && cp == 0x2026u)
            {
                const Glyph* dot = Find(*f, '.');
                for (int d = 0; d < 3 && dot; ++d)
                {
                    gfx::MaskQuad& m = quads[q++];
                    m.x0 = baseX + pen + dot->xoff * scale; m.y0 = base + dot->yoff * scale;
                    m.x1 = m.x0 + dot->w * scale; m.y1 = m.y0 + dot->h * scale;
                    m.u0 = dot->x * invW; m.v0 = dot->y * invH;
                    m.u1 = (dot->x + dot->w) * invW; m.v1 = (dot->y + dot->h) * invH;
                    pen += dot->adv * scale;
                }
                break;
            }
            if (!g) { cp = Fallback(cp); g = Find(*f, cp); }
            if (!g) continue;
            if (prev) pen += KernOf(*f, prev, cp) * scale;
            if (g->w && g->h)
            {
                gfx::MaskQuad& m = quads[q++];
                m.x0 = baseX + pen + g->xoff * scale;
                if (scale == 1.0f) m.x0 = floorf(m.x0 * px + 0.5f) / px;
                m.y0 = base + g->yoff * scale;
                m.x1 = m.x0 + g->w * scale; m.y1 = m.y0 + g->h * scale;
                m.u0 = g->x * invW; m.v0 = g->y * invH;
                m.u1 = (g->x + g->w) * invW; m.v1 = (g->y + g->h) * invH;
            }
            pen += g->adv * scale;
            prev = cp;
        }
        if (shadow >> 24)
        {
            for (int i = 0; i < q; ++i)
            { quads[i].x0 += 1; quads[i].x1 += 1; quads[i].y0 += 1; quads[i].y1 += 1; }
            gfx::MaskQuads(f->tex, quads, q, shadow);
            for (int i = 0; i < q; ++i)
            { quads[i].x0 -= 1; quads[i].x1 -= 1; quads[i].y0 -= 1; quads[i].y1 -= 1; }
        }
        gfx::MaskQuads(f->tex, quads, q, color);
        return pen;
    }

    float Fonts::Draw(const char* utf8, float x, float y, float size, Weight w,
                      DWORD color, float maxWidth, DWORD shadow)
    { return Draw(FromUtf8(utf8).c_str(), x, y, size, w, color, maxWidth, shadow); }

    float Fonts::DrawRight(const wchar_t* text, float right, float y, float size, Weight w,
                           DWORD color, DWORD shadow)
    {
        const float width = Width(text, size, w);
        return Draw(text, right - width, y, size, w, color, 0, shadow);
    }

    void Fonts::Wrap(const wchar_t* text, float size, Weight w, float width,
                     std::vector<std::wstring>& lines, int maxLines)
    {
        lines.clear();
        if (!text) return;
        std::wstring s(text), line;
        size_t i = 0;
        while (i <= s.size())
        {
            // Hard line breaks are kept.
            size_t end = s.find(L'\n', i);
            if (end == std::wstring::npos) end = s.size();
            std::wstring para = s.substr(i, end - i);
            i = end + 1;
            line.clear();
            size_t p = 0;
            while (p <= para.size())
            {
                size_t sp = para.find(L' ', p);
                if (sp == std::wstring::npos) sp = para.size();
                std::wstring word = para.substr(p, sp - p);
                p = sp + 1;
                std::wstring trial = line.empty() ? word : line + L" " + word;
                if (!line.empty() && Width(trial.c_str(), size, w) > width)
                {
                    lines.push_back(line);
                    line = word;
                }
                else line = trial;
                if (sp >= para.size()) break;
            }
            lines.push_back(line);
            if (end >= s.size()) break;
        }
        if (maxLines > 0 && (int)lines.size() > maxLines)
        {
            lines.resize(maxLines);
            lines.back() += L"\x2026";   // Draw() also clamps it with maxWidth
        }
    }

    std::wstring Fonts::FromUtf8(const char* s)
    {
        std::wstring out;
        if (!s) return out;
        const unsigned char* p = (const unsigned char*)s;
        while (*p)
        {
            unsigned c = *p++;
            if (c >= 0xC0 && c < 0xE0 && (*p & 0xC0) == 0x80) { c = ((c & 0x1F) << 6) | (*p++ & 0x3F); }
            else if (c >= 0xE0 && c < 0xF0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80)
            { c = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F); p += 2; }
            else if (c >= 0x80 && c < 0xC0) c = '?';
            out.push_back((wchar_t)c);
        }
        return out;
    }
}
