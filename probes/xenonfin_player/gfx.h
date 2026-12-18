// gfx.h - XenonFin 2D primitives for the NXE UI.
//
// All coordinates are DESIGN units (640x480, the 4:3 CRT layout); a global
// transform maps them to backbuffer pixels. Every vertex is
//   float x, y, z, w, u, v, r, g, b, a
// (POSITION float4 @0, TEXCOORD0 float2 @16, TEXCOORD1 float4 @24), the same
// position/uv layout as FFPlayer's proven QuadVertex (FFPlayer.cpp:51).
// Colours are ARGB DWORDs (0xAARRGGBB) and are converted to floats on the
// CPU, so no byte-order issue reaches the GPU.
#pragma once
#include <xtl.h>

namespace gfx
{
    bool Startup(IDirect3DDevice9* device, int backW, int backH);

    // Design units -> pixels: px = ox + x * scale.
    void SetTransform(float ox, float oy, float scale);
    // Multiplies the alpha of everything drawn afterwards (screen fades).
    void SetAlpha(float a);
    float GetAlpha();
    float Scale();

    // Solid and gradient rectangles.
    void Rect(float x, float y, float w, float h, DWORD c);
    void VGradient(float x, float y, float w, float h, DWORD top, DWORD bottom);
    void HGradient(float x, float y, float w, float h, DWORD left, DWORD right);

    // Rounded rectangle (9-slice, anti-aliased corners), vertical gradient fill.
    void RoundRect(float x, float y, float w, float h, float r, DWORD top, DWORD bottom);
    inline void RoundRect(float x, float y, float w, float h, float r, DWORD c)
    { RoundRect(x, y, w, h, r, c, c); }
    // Panel: rounded border colour, then the inset fill on top (use an
    // (almost) opaque fill; a translucent fill shows the border through it).
    void RoundPanel(float x, float y, float w, float h, float r, DWORD fillTop,
                    DWORD fillBottom, DWORD border, float t);

    // Image (ARGB texture) with a vertical tint gradient; uv window selectable
    // (v0 > v1 flips vertically, used for floor reflections).
    void Image(IDirect3DTexture9* tex, float x, float y, float w, float h,
               DWORD tintTop = 0xFFFFFFFF, DWORD tintBottom = 0xFFFFFFFF,
               float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1);

    // Image with anti-aliased rounded corners (radius r in design units). With
    // a flipped uv window the corners follow the drawn rectangle.
    void RoundImage(IDirect3DTexture9* tex, float x, float y, float w, float h, float r,
                    DWORD tintTop = 0xFFFFFFFF, DWORD tintBottom = 0xFFFFFFFF,
                    float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1);

    // Batched L8 mask quads (glyphs). Positions are design units; uv in 0..1.
    struct MaskQuad { float x0, y0, x1, y1, u0, v0, u1, v1; };
    void MaskQuads(IDirect3DTexture9* l8, const MaskQuad* q, int count, DWORD color);

    // Ellipse ring texture (procedural), for the sphere ripples.
    void Ring(float cx, float cy, float rx, float ry, DWORD c);
    // Soft round blob (procedural), for glows and the sphere.
    void Blob(float cx, float cy, float rx, float ry, DWORD c);

    // Scissor in design units.
    void Clip(float x, float y, float w, float h);
    void NoClip();

    // Texture helpers (CPU upload, main thread).
    IDirect3DTexture9* CreateArgb(int w, int h, const DWORD* pixels);   // 0xAARRGGBB
    IDirect3DTexture9* CreateL8(int w, int h, const unsigned char* pixels);
    void Release(IDirect3DTexture9*& tex);   // waits for the GPU first
}
