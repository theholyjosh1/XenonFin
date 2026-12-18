// xf_font.h - baked font packs (.xfp from tools/fontbake) for the NXE UI.
// Text is drawn exactly as given (never upper-cased). Characters missing from
// the font fall back to '?'.
#pragma once
#include <xtl.h>
#include <string>
#include <vector>

namespace xf
{
    enum Weight { Regular = 0, Medium = 1, Bold = 2 };

    class Fonts
    {
    public:
        Fonts();
        ~Fonts();

        // Loads a pack (e.g. game:\convection.xfp). Returns false if missing.
        bool Load(const char* path);
        bool Ready() const { return !m_fonts.empty(); }
        const char* Name() const { return m_name.c_str(); }

        // x, y = top-left of the line box in design units. size may be any
        // value: the nearest baked size >= size is scaled down. maxWidth > 0
        // truncates with an ellipsis. Returns the drawn width.
        float Draw(const wchar_t* text, float x, float y, float size, Weight w,
                   DWORD color, float maxWidth = 0, DWORD shadow = 0);
        float Draw(const char* utf8, float x, float y, float size, Weight w,
                   DWORD color, float maxWidth = 0, DWORD shadow = 0);
        // Right-aligned / centred helpers.
        float DrawRight(const wchar_t* text, float right, float y, float size, Weight w,
                        DWORD color, DWORD shadow = 0);

        float Width(const wchar_t* text, float size, Weight w);
        float Width(const char* utf8, float size, Weight w);
        float LineHeight(float size, Weight w);
        float Ascent(float size, Weight w);

        // Word wrap into lines of at most width; maxLines > 0 ellipsises the last.
        void Wrap(const wchar_t* text, float size, Weight w, float width,
                  std::vector<std::wstring>& lines, int maxLines = 0);

        static std::wstring FromUtf8(const char* s);

    private:
        struct Glyph { unsigned short cp, x, y; unsigned char w, h; signed char xoff, yoff; float adv; };
        struct Kern { unsigned int pair; float adj; };
        struct Font
        {
            int weight, size, ascent, descent, lineHeight, atlasW, atlasH;
            std::vector<Glyph> glyphs;   // sorted by code point
            std::vector<Kern> kerns;     // sorted by pair
            IDirect3DTexture9* tex;
        };
        const Font* Pick(float size, Weight w, float& scale) const;
        const Glyph* Find(const Font& f, unsigned cp) const;
        float KernOf(const Font& f, unsigned a, unsigned b) const;
        float Measure(const Font& f, const wchar_t* s, int n, float scale) const;

        std::vector<Font> m_fonts;
        std::string m_name;
    };
}
