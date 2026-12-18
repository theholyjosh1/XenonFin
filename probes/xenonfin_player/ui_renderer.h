// ui_renderer.h - XenonFin's NXE-style D3D UI layer, built on the engine's
// proven Draw primitives (no changes to the playback thread/audio/network).
#pragma once
#include <xtl.h>
#include "Draw.h"

namespace xfui
{
    enum FontWeight { WeightRegular = 0, WeightLight = 1, WeightBold = 2 };

    // Cubic ease-out; t is clamped to 0..1.
    float EaseOut(float t);

    struct Tween
    {
        float from, to, startMs, durationMs;
        void Set(float a, float b, DWORD now, DWORD ms)
        { from = a; to = b; startMs = (float)now; durationMs = (float)ms; }
        float Value(DWORD now) const
        {
            if (durationMs <= 0.0f) return to;
            float t = ( (float)now - startMs ) / durationMs;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            return from + ( to - from ) * EaseOut(t);
        }
        bool Done(DWORD now) const { return (float)now - startMs >= durationMs; }
    };

    class UiRenderer
    {
    public:
        UiRenderer();
        ~UiRenderer();

        bool Startup(IDirect3DDevice9* device, int screenW, int screenH);
        void Shutdown();

        // Clip to a rectangle (scissor). Nesting is not supported.
        void BeginClip(int x, int y, int w, int h);
        void EndClip();

        void Rect(float x, float y, float w, float h, DWORD color);
        void Frame(float x, float y, float w, float h, float thickness, DWORD color);

        // Vertical gradient: top colour at y, bottom colour at y+h.
        void Gradient(float x, float y, float w, float h, DWORD top, DWORD bottom);

        // 9-sliced rounded rectangle from a pre-generated corner texture.
        void RoundRect(float x, float y, float w, float h, float radius,
                       DWORD fill, DWORD border = 0, float borderW = 0.0f);

        // White gloss over the top half of a selected row.
        void Gloss(float x, float y, float w, float h, DWORD color);

        // Baked glyph atlas text. No font parsing on the console.
        void Text(const char* text, float x, float y, int size,
                  FontWeight weight, DWORD color, bool shadow = true);
        float TextWidth(const char* text, int size, FontWeight weight);

        // Procedural sphere ripple rings (three expanding ellipses).
        void Rings(float cx, float cy, float rx, DWORD color, DWORD now);

        // Stretch an externally supplied texture (posters/backdrops).
        void Image(IDirect3DTexture9* tex, float x, float y, float w, float h,
                   DWORD tint = 0xFFFFFFFF);

        // P0 feature switches: each effect can be disabled independently.
        void SetFeatures(bool textures, bool text, bool images,
                         bool gloss, bool ripple)
        {
            m_useTextures = textures; m_useText = text; m_useImages = images;
            m_useGloss = gloss; m_useRipple = ripple;
        }
        bool Ready() const { return m_ready; }

    private:
        IDirect3DDevice9* m_device;
        IDirect3DTexture9* m_gradient;
        IDirect3DTexture9* m_round;
        IDirect3DTexture9* m_ring;
        IDirect3DTexture9* m_atlas[3];
        float m_screenW, m_screenH;
        bool m_ready, m_clipped;
        bool m_useTextures, m_useText, m_useImages, m_useGloss, m_useRipple;
    };
}
