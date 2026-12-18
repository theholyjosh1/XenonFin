#pragma once
#include <xtl.h>

// Alpha-blended rectangles and images in screen pixels.
namespace Draw
{
    bool Startup( IDirect3DDevice9* device, int screenWidth, int screenHeight );

    // color is ARGB; alpha < 255 blends over what's already there.
    void Rect( float x0, float y0, float x1, float y1, DWORD color );

    // Texture stretched over the rectangle, multiplied by tint (ARGB; 0xFFFFFFFF = as is).
    void Image( IDirect3DTexture9* tex, float x0, float y0, float x1, float y1, DWORD tint = 0xFFFFFFFF );

    // Same as Image, but samples only the given UV window (baked glyph atlases).
    void ImageRect( IDirect3DTexture9* tex, float x0, float y0, float x1, float y1,
                    float u0, float v0, float u1, float v1, DWORD tint = 0xFFFFFFFF );

    // Xbox 360 proven path: D3DFMT_LIN_L8 mask sampled with .r in ps_2_0,
    // multiplied by tint (same approach as FFPlayer::RenderFrame).
    void Mask( IDirect3DTexture9* tex, float x0, float y0, float x1, float y1,
               DWORD tint );
    void MaskRect( IDirect3DTexture9* tex, float x0, float y0, float x1, float y1,
                   float u0, float v0, float u1, float v1, DWORD tint );

    // Outline of the given thickness inside the rectangle.
    void Frame( float x0, float y0, float x1, float y1, float thickness, DWORD color );
}
