// ui_renderer.cpp - NXE-style UI primitives on top of Draw's proven quads.
#include <xtl.h>
#include <stdio.h>
#include <string.h>
#include "ui_renderer.h"
#include "Draw.h"
#include "Log.h"
#include "theme.h"
#include "glyph_atlas.h"

namespace xfui
{
    namespace
    {
        IDirect3DTexture9* MakeTexture(IDirect3DDevice9* dev, int w, int h,
                                       void (*fill)(unsigned char*, int, int, int))
        {
            IDirect3DTexture9* tex = NULL;
            if (FAILED(dev->CreateTexture(w, h, 1, 0, D3DFMT_LIN_L8,
                                          0 /*D3DPOOL_DEFAULT*/, &tex, NULL)))
                return NULL;
            D3DLOCKED_RECT lr;
            memset(&lr, 0, sizeof(lr));
            tex->BlockUntilNotBusy();   // proven video path: FFPlayer.cpp:1148
            tex->LockRect(0, &lr, NULL, 0);
            unsigned char* row = (unsigned char*)lr.pBits;
            for (int y = 0; y < h; ++y)
            {
                fill(row, w, h, y);
                row += lr.Pitch;
            }
            tex->UnlockRect(0);
            return tex;
        }

        void FillGradient(unsigned char* p, int w, int h, int y)
        {
            const int a = 255 - (int)(254.0f * (float)y / (float)(h - 1));
            for (int x = 0; x < w; ++x)
                p[x] = (unsigned char)a;
        }

        void FillRound(unsigned char* p, int w, int h, int y)
        {
            const float r = 16.0f;
            for (int x = 0; x < w; ++x)
            {
                float dx = 0.0f, dy = 0.0f;
                if (x < r && y < r) { dx = x - r + 0.5f; dy = y - r + 0.5f; }
                else if (x >= w-r && y < r) { dx = x - (w-r) - 0.5f; dy = y - r + 0.5f; }
                else if (x < r && y >= h-r) { dx = x - r + 0.5f; dy = y - (h-r) - 0.5f; }
                else if (x >= w-r && y >= h-r) { dx = x - (w-r) - 0.5f; dy = y - (h-r) - 0.5f; }
                float d = sqrtf(dx*dx + dy*dy);
                int a = d > r ? 0 : (d > r - 1.5f ? (int)(255.0f * (r - d) / 1.5f) : 255);
                p[x] = (unsigned char)a;
            }
        }

        void FillRing(unsigned char* p, int w, int h, int y)
        {
            const float cx = w * 0.5f, cy = h * 0.5f, r = 52.0f;
            for (int x = 0; x < w; ++x)
            {
                float dx = (x - cx) / 1.0f, dy = (y - cy) / 6.0f;
                float d = sqrtf(dx*dx + dy*dy);
                float a = 255.0f * (1.0f - fabsf(d - r) / 5.0f);
                if (a < 0.0f) a = 0.0f;
                p[x] = (unsigned char)a;
            }
        }

        IDirect3DTexture9* LoadAtlas(IDirect3DDevice9* dev, const char* path)
        {
            HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            if (f == INVALID_HANDLE_VALUE) { Log::Write("UI atlas missing: %s", path); return NULL; }
            const int bytes = glyphs::kAtlasWidth * glyphs::kAtlasHeight;
            unsigned char* data = (unsigned char*)malloc(bytes);
            DWORD read = 0;
            BOOL ok = ReadFile(f, data, bytes, &read, NULL);
            CloseHandle(f);
            if (!ok || read != (DWORD)bytes) { Log::Write("UI atlas short read: %s", path); free(data); return NULL; }
            IDirect3DTexture9* tex = NULL;
            if (FAILED(dev->CreateTexture(glyphs::kAtlasWidth, glyphs::kAtlasHeight, 1, 0,
                                          D3DFMT_LIN_L8, 0 /*D3DPOOL_DEFAULT*/, &tex, NULL)))
            { free(data); return NULL; }
            D3DLOCKED_RECT lr;
            tex->BlockUntilNotBusy();
            tex->LockRect(0, &lr, NULL, 0);
            for (int y = 0; y < glyphs::kAtlasHeight; ++y)
            {
                unsigned char* dst = (unsigned char*)lr.pBits + y * lr.Pitch;
                memcpy(dst, data + y * glyphs::kAtlasWidth, glyphs::kAtlasWidth);
            }
            tex->UnlockRect(0);
            free(data);
            return tex;
        }

        const float* Advances(FontWeight w)
        {
            switch (w)
            {
            case WeightLight: return glyphs::kAdvance_light;
            case WeightBold:  return glyphs::kAdvance_bold;
            default:          return glyphs::kAdvance_regular;
            }
        }
    }

    float EaseOut(float t)
    {
        if (t <= 0.0f) return 0.0f;
        if (t >= 1.0f) return 1.0f;
        const float u = 1.0f - t;
        return 1.0f - u * u * u;
    }

    UiRenderer::UiRenderer()
        : m_device(NULL), m_gradient(NULL), m_round(NULL), m_ring(NULL),
          m_screenW(1280), m_screenH(720), m_ready(false), m_clipped(false),
          m_useTextures(true), m_useText(true), m_useImages(true),
          m_useGloss(true), m_useRipple(true)
    {
        m_atlas[0] = m_atlas[1] = m_atlas[2] = NULL;
    }

    UiRenderer::~UiRenderer() { Shutdown(); }

    bool UiRenderer::Startup(IDirect3DDevice9* device, int screenW, int screenH)
    {
        m_device = device;
        m_screenW = (float)screenW;
        m_screenH = (float)screenH;
        m_gradient = MakeTexture(device, 2, 64, FillGradient);
        m_round = MakeTexture(device, 64, 64, FillRound);
        m_ring = MakeTexture(device, 128, 128, FillRing);
        m_atlas[0] = LoadAtlas(device, "game:\\lato_regular_l8.bin");
        m_atlas[1] = LoadAtlas(device, "game:\\lato_light_l8.bin");
        m_atlas[2] = LoadAtlas(device, "game:\\lato_bold_l8.bin");
        m_ready = m_gradient && m_round && m_ring && m_atlas[0] && m_atlas[1] && m_atlas[2];
        Log::Write("UI renderer ready=%d gradient=%d round=%d ring=%d atlas=%d/%d/%d",
                   m_ready ? 1 : 0, m_gradient ? 1 : 0, m_round ? 1 : 0, m_ring ? 1 : 0,
                   m_atlas[0] ? 1 : 0, m_atlas[1] ? 1 : 0, m_atlas[2] ? 1 : 0);
        return m_ready;
    }

    void UiRenderer::Shutdown()
    {
        if (!m_device) return;
        if (m_gradient) m_gradient->Release();
        if (m_round) m_round->Release();
        if (m_ring) m_ring->Release();
        for (int i = 0; i < 3; ++i) if (m_atlas[i]) m_atlas[i]->Release();
        m_gradient = m_round = m_ring = NULL;
        m_atlas[0] = m_atlas[1] = m_atlas[2] = NULL;
        m_device = NULL;
        m_ready = false;
    }

    void UiRenderer::BeginClip(int x, int y, int w, int h)
    {
        if (!m_device || m_clipped) return;
        RECT r;
        r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
        m_device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
        m_device->SetScissorRect(&r);
        m_clipped = true;
    }

    void UiRenderer::EndClip()
    {
        if (!m_device || !m_clipped) return;
        m_device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        m_clipped = false;
    }

    void UiRenderer::Rect(float x, float y, float w, float h, DWORD color)
    { Draw::Rect(x, y, x + w, y + h, color); }

    void UiRenderer::Frame(float x, float y, float w, float h, float k, DWORD color)
    { Draw::Frame(x, y, x + w, y + h, k, color); }

    void UiRenderer::Gradient(float x, float y, float w, float h, DWORD top, DWORD bottom)
    {
        if (!m_useTextures) { Rect(x, y, w, h, top); return; }
        Rect(x, y, w, h, bottom);
        if (m_gradient) Draw::Mask(m_gradient, x, y, x + w, y + h, top);
    }

    void UiRenderer::RoundRect(float x, float y, float w, float h, float radius,
                               DWORD fill, DWORD border, float borderW)
    {
        if (!m_useTextures || !m_round || w < 2.0f || h < 2.0f)
        { Rect(x, y, w, h, fill); if (border && borderW > 0.0f) Frame(x, y, w, h, borderW, border); return; }
        const float c = 16.0f;         // the texture's corner cell
        if (border && borderW > 0.0f)
        {
            const float b = borderW;
            RoundRect(x, y, w, h, radius, border, 0, 0.0f);
            x += b; y += b; w -= 2*b; h -= 2*b;
        }
        // Four corners.
        Draw::Mask(m_round, x, y, x+c, y+c, fill);
        Draw::Mask(m_round, x+w-c, y, x+w, y+c, fill);
        Draw::Mask(m_round, x, y+h-c, x+c, y+h, fill);
        Draw::Mask(m_round, x+w-c, y+h-c, x+w, y+h, fill);
        // Four stretched edges and the centre.
        if (w > 2*c)
        {
            Draw::Mask(m_round, x+c, y, x+w-c, y+c, fill);
            Draw::Mask(m_round, x+c, y+h-c, x+w-c, y+h, fill);
        }
        if (h > 2*c)
        {
            Draw::Mask(m_round, x, y+c, x+c, y+h-c, fill);
            Draw::Mask(m_round, x+w-c, y+c, x+w, y+h-c, fill);
        }
        if (w > 2*c && h > 2*c)
            Draw::Mask(m_round, x+c, y+c, x+w-c, y+h-c, fill);
    }

    void UiRenderer::Gloss(float x, float y, float w, float h, DWORD color)
    { if (m_useGloss) Gradient(x, y, w, h * 0.5f, color, 0x00000000); }

    void UiRenderer::Text(const char* text, float x, float y, int size,
                          FontWeight weight, DWORD color, bool shadow)
    {
        if (!m_useText || !text || !m_atlas[weight]) return;
        const float scale = (float)size / 28.0f;
        const float cell = glyphs::kCell * scale;
        const float inv = 1.0f / (float)glyphs::kAtlasWidth;
        const float* adv = Advances(weight);
        const float sx = x, sy = y;
        if (shadow) Text(text, sx + 1.0f, sy + 1.0f, size, weight, 0xC0000000, false);
        for (const char* p = text; *p != '\0'; ++p)
        {
            const unsigned char c = (unsigned char)*p;
            if (c < glyphs::kFirst || c >= glyphs::kFirst + glyphs::kCount)
            { x += cell * 0.5f; continue; }
            const int idx = c - glyphs::kFirst;
            const int col = idx % 16, row = idx / 16;
            const float u0 = col * glyphs::kCell * inv;
            const float v0 = row * glyphs::kCell * inv;
            const float u1 = u0 + glyphs::kCell * inv;
            const float v1 = v0 + glyphs::kCell * inv;
            Draw::MaskRect(m_atlas[weight], x, y, x + cell, y + cell,
                            u0, v0, u1, v1, color);
            x += adv[idx] * scale;
        }
    }

    float UiRenderer::TextWidth(const char* text, int size, FontWeight weight)
    {
        if (!text) return 0.0f;
        const float scale = (float)size / 28.0f;
        const float* adv = Advances(weight);
        float w = 0.0f;
        for (const char* p = text; *p != '\0'; ++p)
        {
            const unsigned char c = (unsigned char)*p;
            w += (c >= glyphs::kFirst && c < glyphs::kFirst + glyphs::kCount)
                 ? adv[c - glyphs::kFirst] * scale : 16.0f * scale;
        }
        return w;
    }

    void UiRenderer::Rings(float cx, float cy, float rx, DWORD color, DWORD now)
    {
        if (!m_useRipple || !m_ring) return;
        const float period = (float)theme::kRingPeriodMs;
        const float fade = (float)theme::kRingFadeMs;
        for (int i = 0; i < (int)theme::kRingCount; ++i)
        {
            float age = fmodf((float)now + i * period / theme::kRingCount, period);
            float t = age / fade;
            if (t > 1.0f) continue;
            float scale = rx * (0.55f + 0.75f * EaseOut(t));
            DWORD c = (color & 0x00FFFFFF) | ((DWORD)((1.0f - t) * ((color >> 24) & 255)) << 24);
            Draw::Mask(m_ring, cx - scale, cy - scale * 0.16f,
                        cx + scale, cy + scale * 0.16f, c);
        }
    }

    void UiRenderer::Image(IDirect3DTexture9* tex, float x, float y, float w, float h, DWORD tint)
    { if (m_useImages) Draw::Image(tex, x, y, x + w, y + h, tint); }
}
