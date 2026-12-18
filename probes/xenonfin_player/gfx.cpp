// gfx.cpp - see gfx.h. Shaders are compiled at startup with D3DXCompileShader
// exactly like the engine's Draw.cpp (vs_3_0/ps_3_0, proven on hardware).
#include <xtl.h>
#include <d3dx9.h>
#include <math.h>
#include <string.h>
#include "gfx.h"
#include "Log.h"

namespace gfx
{
    namespace
    {
        struct V { float x, y, z, w, u, v, r, g, b, a; };

        IDirect3DDevice9* g_dev = NULL;
        IDirect3DVertexShader9* g_vs = NULL;
        IDirect3DPixelShader9* g_psCol = NULL;
        IDirect3DPixelShader9* g_psTex = NULL;
        IDirect3DPixelShader9* g_psMask = NULL;
        IDirect3DPixelShader9* g_psRound = NULL;   // texture with rounded-corner coverage
        IDirect3DVertexDeclaration9* g_decl = NULL;
        IDirect3DTexture9* g_round = NULL;   // L8 circle, radius 32 in 64x64
        IDirect3DTexture9* g_ring = NULL;    // L8 thin circle outline
        IDirect3DTexture9* g_blob = NULL;    // L8 soft radial falloff
        float g_bw = 640, g_bh = 480;
        float g_ox = 0, g_oy = 0, g_s = 1;

        enum { MAX_QUADS = 512 };
        V g_buf[MAX_QUADS * 6];

        const char* VS =
            "struct I { float4 p : POSITION; float2 uv : TEXCOORD0; float4 c : TEXCOORD1; };\n"
            "struct O { float4 p : POSITION; float2 uv : TEXCOORD0; float4 c : TEXCOORD1; };\n"
            "O main( I i ) { O o; o.p = i.p; o.uv = i.uv; o.c = i.c; return o; }\n";
        const char* PS_COL =
            "float4 main( float2 uv : TEXCOORD0, float4 c : TEXCOORD1 ) : COLOR { return c; }\n";
        const char* PS_TEX =
            "sampler2D t : register( s0 );\n"
            "float4 main( float2 uv : TEXCOORD0, float4 c : TEXCOORD1 ) : COLOR\n"
            "{ return tex2D( t, uv ) * c; }\n";
        const char* PS_MASK =
            "sampler2D t : register( s0 );\n"
            "float4 main( float2 uv : TEXCOORD0, float4 c : TEXCOORD1 ) : COLOR\n"
            "{ return float4( c.rgb, c.a * tex2D( t, uv ).r ); }\n";

        // Rounded image: c0 = (u0, v0, 1/(u1-u0), 1/(v1-v0)), c1 = (w px, h px, radius px, 0).
        // p is the pixel position inside the rectangle; d is the signed distance
        // to the rounded rectangle, giving ~1 px anti-aliased corners.
        const char* PS_ROUND =
            "sampler2D t : register( s0 );\n"
            "float4 r0 : register( c0 );\n"
            "float4 r1 : register( c1 );\n"
            "float4 main( float2 uv : TEXCOORD0, float4 c : TEXCOORD1 ) : COLOR\n"
            "{\n"
            "  float2 p = ( uv - r0.xy ) * r0.zw * r1.xy;\n"
            "  float2 h = r1.xy * 0.5;\n"
            "  float2 q = abs( p - h ) - ( h - r1.zz );\n"
            "  float d = length( max( q, 0.0 ) ) - r1.z;\n"
            "  float4 o = tex2D( t, uv ) * c;\n"
            "  o.a *= saturate( 0.5 - d );\n"
            "  return o;\n"
            "}\n";

        const D3DVERTEXELEMENT9 ELEMENTS[] =
        {
            { 0, 0,  D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            { 0, 16, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
            { 0, 24, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1 },
            D3DDECL_END()
        };

        bool Compile(const char* src, const char* profile, ID3DXBuffer** code)
        {
            ID3DXBuffer* errors = NULL;
            HRESULT hr = D3DXCompileShader(src, (UINT)strlen(src), NULL, NULL, "main",
                                           profile, 0, code, &errors, NULL);
            if (FAILED(hr))
                Log::Write("gfx shader: %s", errors ? (const char*)errors->GetBufferPointer() : "?");
            if (errors) errors->Release();
            return SUCCEEDED(hr);
        }

        float g_alpha = 1.0f;

        void SetColor(V& v, DWORD c)
        {
            v.r = ((c >> 16) & 255) / 255.0f;
            v.g = ((c >> 8) & 255) / 255.0f;
            v.b = (c & 255) / 255.0f;
            v.a = (c >> 24) / 255.0f * g_alpha;
        }

        DWORD Lerp(DWORD a, DWORD b, float t)
        {
            if (t <= 0) return a;
            if (t >= 1) return b;
            DWORD out = 0;
            for (int s = 0; s < 32; s += 8)
            {
                const float ca = (float)((a >> s) & 255), cb = (float)((b >> s) & 255);
                out |= ((DWORD)(ca + (cb - ca) * t + 0.5f) & 255) << s;
            }
            return out;
        }

        // Emits one quad (two triangles) in design units.
        V* Quad(V* p, float x0, float y0, float x1, float y1, float u0, float v0,
                float u1, float v1, DWORD c00, DWORD c10, DWORD c01, DWORD c11)
        {
            const float l = (g_ox + x0 * g_s) / g_bw * 2.0f - 1.0f;
            const float r = (g_ox + x1 * g_s) / g_bw * 2.0f - 1.0f;
            const float t = 1.0f - (g_oy + y0 * g_s) / g_bh * 2.0f;
            const float b = 1.0f - (g_oy + y1 * g_s) / g_bh * 2.0f;
            V tl = { l, t, 0, 1, u0, v0 }, tr = { r, t, 0, 1, u1, v0 };
            V bl = { l, b, 0, 1, u0, v1 }, br = { r, b, 0, 1, u1, v1 };
            SetColor(tl, c00); SetColor(tr, c10); SetColor(bl, c01); SetColor(br, c11);
            p[0] = tl; p[1] = tr; p[2] = bl;
            p[3] = bl; p[4] = tr; p[5] = br;
            return p + 6;
        }

        void Flush(V* end, IDirect3DTexture9* tex, IDirect3DPixelShader9* ps)
        {
            const int verts = (int)(end - g_buf);
            if (verts <= 0 || !g_dev || !ps) return;
            g_dev->SetVertexDeclaration(g_decl);
            g_dev->SetVertexShader(g_vs);
            g_dev->SetPixelShader(ps);
            g_dev->SetTexture(0, tex);
            if (tex)
            {
                g_dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
                g_dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
                g_dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
                g_dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            }
            g_dev->SetRenderState(D3DRS_ZENABLE, FALSE);
            g_dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
            g_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
            g_dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            g_dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            g_dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, verts / 3, g_buf, sizeof(V));
            g_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            g_dev->SetTexture(0, NULL);
            g_dev->SetVertexShader(NULL);
            g_dev->SetPixelShader(NULL);
        }

        IDirect3DTexture9* MakeL8(int w, int h, unsigned char (*fn)(float, float))
        {
            unsigned char* px = new unsigned char[w * h];
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    px[y * w + x] = fn((x + 0.5f) / w * 2.0f - 1.0f, (y + 0.5f) / h * 2.0f - 1.0f);
            IDirect3DTexture9* t = CreateL8(w, h, px);
            delete[] px;
            return t;
        }
        unsigned char Clamp255(float v) { return (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v); }
        // Edge anti-aliasing over ~1.5 texels of the 64-texel circle.
        unsigned char RoundFn(float x, float y) { return Clamp255((1.0f - sqrtf(x*x + y*y)) * 32.0f / 1.5f * 255.0f); }
        unsigned char RingFn(float x, float y)
        { const float d = fabsf(sqrtf(x*x + y*y) - 0.94f); return Clamp255((1.0f - d / 0.035f) * 255.0f); }
        unsigned char BlobFn(float x, float y)
        { const float d = 1.0f - sqrtf(x*x + y*y); return Clamp255(d <= 0 ? 0 : d * d * (3 - 2 * d) * 255.0f); }
    }

    bool Startup(IDirect3DDevice9* device, int backW, int backH)
    {
        g_dev = device;
        g_bw = (float)backW;
        g_bh = (float)backH;
        ID3DXBuffer* code = NULL;
        if (!Compile(VS, "vs_3_0", &code)) return false;
        device->CreateVertexShader((const DWORD*)code->GetBufferPointer(), &g_vs);
        code->Release();
        if (!Compile(PS_COL, "ps_3_0", &code)) return false;
        device->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &g_psCol);
        code->Release();
        if (!Compile(PS_TEX, "ps_3_0", &code)) return false;
        device->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &g_psTex);
        code->Release();
        if (!Compile(PS_MASK, "ps_3_0", &code)) return false;
        device->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &g_psMask);
        code->Release();
        if (!Compile(PS_ROUND, "ps_3_0", &code)) return false;
        device->CreatePixelShader((const DWORD*)code->GetBufferPointer(), &g_psRound);
        code->Release();
        device->CreateVertexDeclaration(ELEMENTS, &g_decl);
        g_round = MakeL8(64, 64, RoundFn);
        g_ring = MakeL8(256, 256, RingFn);
        g_blob = MakeL8(64, 64, BlobFn);
        const bool ok = g_vs && g_psCol && g_psTex && g_psMask && g_psRound && g_decl && g_round && g_ring && g_blob;
        Log::Write("GFX ready=%d back=%dx%d", ok ? 1 : 0, backW, backH);
        return ok;
    }

    void SetTransform(float ox, float oy, float scale) { g_ox = ox; g_oy = oy; g_s = scale; }
    float Scale() { return g_s; }

    void Rect(float x, float y, float w, float h, DWORD c)
    { Flush(Quad(g_buf, x, y, x + w, y + h, 0, 0, 0, 0, c, c, c, c), NULL, g_psCol); }

    void VGradient(float x, float y, float w, float h, DWORD top, DWORD bottom)
    { Flush(Quad(g_buf, x, y, x + w, y + h, 0, 0, 0, 0, top, top, bottom, bottom), NULL, g_psCol); }

    void HGradient(float x, float y, float w, float h, DWORD left, DWORD right)
    { Flush(Quad(g_buf, x, y, x + w, y + h, 0, 0, 0, 0, left, right, left, right), NULL, g_psCol); }

    void RoundRect(float x, float y, float w, float h, float r, DWORD top, DWORD bottom)
    {
        if (w <= 0 || h <= 0) return;
        if (r > w * 0.5f) r = w * 0.5f;
        if (r > h * 0.5f) r = h * 0.5f;
        if (r < 0.5f) { VGradient(x, y, w, h, top, bottom); return; }
        const float xs[4] = { x, x + r, x + w - r, x + w };
        const float ys[4] = { y, y + r, y + h - r, y + h };
        const float us[4] = { 0.0f, 0.5f, 0.5f, 1.0f };
        DWORD cs[4];
        for (int i = 0; i < 4; ++i) cs[i] = Lerp(top, bottom, (ys[i] - y) / h);
        V* p = g_buf;
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i)
            {
                if (xs[i + 1] <= xs[i] || ys[j + 1] <= ys[j]) continue;
                p = Quad(p, xs[i], ys[j], xs[i + 1], ys[j + 1], us[i], us[j], us[i + 1], us[j + 1],
                         cs[j], cs[j], cs[j + 1], cs[j + 1]);
            }
        Flush(p, g_round, g_psMask);
    }

    void RoundPanel(float x, float y, float w, float h, float r, DWORD fillTop,
                    DWORD fillBottom, DWORD border, float t)
    {
        if (t > 0 && (border >> 24) != 0) RoundRect(x, y, w, h, r, border, border);
        RoundRect(x + t, y + t, w - 2 * t, h - 2 * t, r > t ? r - t : 0, fillTop, fillBottom);
    }

    void Image(IDirect3DTexture9* tex, float x, float y, float w, float h,
               DWORD tintTop, DWORD tintBottom, float u0, float v0, float u1, float v1)
    {
        if (!tex) return;
        Flush(Quad(g_buf, x, y, x + w, y + h, u0, v0, u1, v1, tintTop, tintTop,
                   tintBottom, tintBottom), tex, g_psTex);
    }

    void RoundImage(IDirect3DTexture9* tex, float x, float y, float w, float h, float r,
                    DWORD tintTop, DWORD tintBottom, float u0, float v0, float u1, float v1)
    {
        if (!tex || w <= 0 || h <= 0) return;
        if (r > w * 0.5f) r = w * 0.5f;
        if (r > h * 0.5f) r = h * 0.5f;
        if (r * g_s < 0.5f || !g_psRound) { Image(tex, x, y, w, h, tintTop, tintBottom, u0, v0, u1, v1); return; }
        // IDirect3DDevice9::SetPixelShaderConstantF(UINT, const float*, DWORD): xbox\d3d9.h:1929.
        const float c[8] = { u0, v0, 1.0f / (u1 - u0), 1.0f / (v1 - v0), w * g_s, h * g_s, r * g_s, 0 };
        g_dev->SetPixelShaderConstantF(0, c, 2);
        Flush(Quad(g_buf, x, y, x + w, y + h, u0, v0, u1, v1, tintTop, tintTop,
                   tintBottom, tintBottom), tex, g_psRound);
    }

    void MaskQuads(IDirect3DTexture9* l8, const MaskQuad* q, int count, DWORD color)
    {
        if (!l8) return;
        while (count > 0)
        {
            const int n = count > MAX_QUADS ? MAX_QUADS : count;
            V* p = g_buf;
            for (int i = 0; i < n; ++i)
                p = Quad(p, q[i].x0, q[i].y0, q[i].x1, q[i].y1, q[i].u0, q[i].v0, q[i].u1,
                         q[i].v1, color, color, color, color);
            Flush(p, l8, g_psMask);
            q += n;
            count -= n;
        }
    }

    void Ring(float cx, float cy, float rx, float ry, DWORD c)
    { Flush(Quad(g_buf, cx - rx, cy - ry, cx + rx, cy + ry, 0, 0, 1, 1, c, c, c, c), g_ring, g_psMask); }

    void Blob(float cx, float cy, float rx, float ry, DWORD c)
    { Flush(Quad(g_buf, cx - rx, cy - ry, cx + rx, cy + ry, 0, 0, 1, 1, c, c, c, c), g_blob, g_psMask); }

    void Clip(float x, float y, float w, float h)
    {
        RECT r;
        r.left = (LONG)(g_ox + x * g_s);
        r.top = (LONG)(g_oy + y * g_s);
        r.right = (LONG)(g_ox + (x + w) * g_s + 0.999f);
        r.bottom = (LONG)(g_oy + (y + h) * g_s + 0.999f);
        g_dev->SetScissorRect(&r);
        g_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
    }

    void NoClip() { if (g_dev) g_dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE); }

    IDirect3DTexture9* CreateArgb(int w, int h, const DWORD* pixels)
    {
        IDirect3DTexture9* tex = NULL;
        if (!g_dev || w <= 0 || h <= 0 ||
            FAILED(g_dev->CreateTexture(w, h, 1, 0, D3DFMT_LIN_A8R8G8B8, 0, &tex, NULL)))
            return NULL;
        D3DLOCKED_RECT lr;
        tex->BlockUntilNotBusy();
        if (FAILED(tex->LockRect(0, &lr, NULL, 0))) { tex->Release(); return NULL; }
        for (int y = 0; y < h; ++y)
            memcpy((unsigned char*)lr.pBits + y * lr.Pitch, pixels + y * w, w * 4);
        tex->UnlockRect(0);
        return tex;
    }

    IDirect3DTexture9* CreateL8(int w, int h, const unsigned char* pixels)
    {
        IDirect3DTexture9* tex = NULL;
        if (!g_dev || w <= 0 || h <= 0 ||
            FAILED(g_dev->CreateTexture(w, h, 1, 0, D3DFMT_LIN_L8, 0, &tex, NULL)))
            return NULL;
        D3DLOCKED_RECT lr;
        tex->BlockUntilNotBusy();
        if (FAILED(tex->LockRect(0, &lr, NULL, 0))) { tex->Release(); return NULL; }
        for (int y = 0; y < h; ++y)
            memcpy((unsigned char*)lr.pBits + y * lr.Pitch, pixels + y * w, w);
        tex->UnlockRect(0);
        return tex;
    }

    void Release(IDirect3DTexture9*& tex)
    {
        if (!tex) return;
        tex->BlockUntilNotBusy();   // freeing a texture the GPU reads crashes (ImageCache.cpp:150)
        tex->Release();
        tex = NULL;
    }
}

namespace gfx
{
    void SetAlpha(float a) { g_alpha = a < 0 ? 0 : a > 1 ? 1 : a; }
    float GetAlpha() { return g_alpha; }
}

