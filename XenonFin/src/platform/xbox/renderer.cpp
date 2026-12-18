// renderer.cpp - minimal D3D9 2D renderer for the Xbox 360 platform layer.
//
// The text path is deliberately self-contained: an embedded 5x7 bitmap font is
// expanded into coloured quads and submitted with DrawPrimitiveUP. The shader
// pair and draw call are the same APIs used by the installed TriangleHLSL
// sample. No XUI font/TTF asset is required.

#include <xtl.h>
#include <xboxmath.h>
#include <string.h>

#include "renderer.h"
#include "ui/font5x7.h"
#include "xlog.h"

namespace
{
    const unsigned int kMaxVertices = 131072;

    struct Vertex
    {
        FLOAT x;
        FLOAT y;
        FLOAT z;
        DWORD color;
    };

    IDirect3D9*                 g_d3d = NULL;
    IDirect3DDevice9*           g_device = NULL;
    IDirect3DVertexShader9*     g_vertexShader = NULL;
    IDirect3DPixelShader9*      g_pixelShader = NULL;
    IDirect3DVertexDeclaration9* g_vertexDecl = NULL;
    IDirect3DVertexShader9*     g_videoVS = NULL;
    IDirect3DPixelShader9*      g_videoPS = NULL;
    IDirect3DVertexDeclaration9* g_videoDecl = NULL;

    XMMATRIX    g_projection;
    D3DPRESENT_PARAMETERS g_presentParams;
    IDirect3DTexture9* g_videoTexture = NULL;
    RECT          g_videoDest = { 0, 0, 0, 0 };

    // P1 planar YUV ring.
    IDirect3DTexture9* g_yuvTex[renderer::kMaxYuvFrames][3];
    DWORD          g_yuvFence[renderer::kMaxYuvFrames];
    int            g_yuvW = 0, g_yuvH = 0;
    int            g_yuvFrameCount = 0;
    IDirect3DPixelShader9* g_yuvPS = NULL;
    Vertex      g_vertices[kMaxVertices];
    unsigned int g_vertexCount = 0;
    unsigned int g_width = 0;
    unsigned int g_height = 0;

    const char* g_vertexShaderSource =
        " float4x4 matWVP : register(c0);              "
        "                                              "
        " struct VS_IN                                 "
        " {                                            "
        "     float4 ObjPos   : POSITION;              "
        "     float4 Color    : COLOR;                 "
        " };                                           "
        "                                              "
        " struct VS_OUT                                "
        " {                                            "
        "     float4 ProjPos  : POSITION;              "
        "     float4 Color    : COLOR;                 "
        " };                                           "
        "                                              "
        " VS_OUT main( VS_IN In )                      "
        " {                                            "
        "     VS_OUT Out;                              "
        "     Out.ProjPos = mul( matWVP, In.ObjPos );  "
        "     Out.Color = In.Color;                    "
        "     return Out;                              "
        " }                                            ";

    const char* g_pixelShaderSource =
        " struct PS_IN                                 "
        " {                                            "
        "     float4 Color : COLOR;                    "
        " };                                           "
        "                                              "
        " float4 main( PS_IN In ) : COLOR              "
        " {                                            "
        "     return In.Color;                         "
        " }                                            ";

    const char* g_videoVertexShaderSource =
        " float4x4 matWVP : register(c0);                     "
        " struct VS_IN { float4 ObjPos : POSITION;            "
        "                float2 UV : TEXCOORD0; };           "
        " struct VS_OUT { float4 ProjPos : POSITION;         "
        "                 float2 UV : TEXCOORD0; };          "
        " VS_OUT main( VS_IN In ) { VS_OUT o;                "
        "   o.ProjPos = mul( matWVP, In.ObjPos );            "
        "   o.UV = In.UV; return o; }                        ";

    const char* g_videoPixelShaderSource =
        " sampler2D tex0 : register(s0);                      "
        " struct PS_IN { float2 UV : TEXCOORD0; };            "
        " float4 main( PS_IN In ) : COLOR {                   "
        "   return tex2D( tex0, In.UV ); }                    ";

    // P1: planar YUV420P -> RGB. Y is full resolution at s0, U/V are half
    // resolution at s1/s2; normalised UV addresses the whole plane for each.
    // Matrix numbers come from the stream tags via YuvConstants; the BT.601
    // coefficients follow VideoCamera.cpp:205-214 in the installed XDK.
    const char* g_yuvPixelShaderSource =
        " sampler YTex : register(s0);                              "
        " sampler UTex : register(s1);                              "
        " sampler VTex : register(s2);                              "
        " float4 params0 : register(c0);                            "
        " float4 params1 : register(c1);                            "
        " struct PS_IN { float2 UV : TEXCOORD0; };                  "
        " float4 main( PS_IN In ) : COLOR {                         "
        "   float y = (tex2D(YTex, In.UV).r - params0.x)*params0.y; "
        "   float u = (tex2D(UTex, In.UV).r - params0.z)*params0.w; "
        "   float v = (tex2D(VTex, In.UV).r - params0.z)*params0.w; "
        "   float3 rgb;                                            "
        "   rgb.r = y + params1.x * v;                             "
        "   rgb.g = y - params1.y * u - params1.z * v;             "
        "   rgb.b = y + params1.w * u;                             "
        "   return float4(rgb, 1.0f);                              "
        " }                                                        ";

    DWORD ToD3DColor(unsigned int rgb)
    {
        return D3DCOLOR_XRGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
    }

    void LogCompileError(const char* stage, ID3DXBuffer* errors)
    {
        if (errors != NULL && errors->GetBufferPointer() != NULL)
            XLOG_ERROR("%s shader compile failed: %s", stage,
                       (const char*)errors->GetBufferPointer());
        else
            XLOG_ERROR("%s shader compile failed (no compiler message)", stage);
    }

    void Flush()
    {
        if (g_device == NULL || g_vertexCount == 0)
            return;

        g_device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,
                                  g_vertexCount / 3,
                                  g_vertices,
                                  sizeof(Vertex));
        g_vertexCount = 0;
    }

    void AddQuad(float x, float y, float width, float height, DWORD color)
    {
        if (g_vertexCount + 6 > kMaxVertices)
            Flush();

        if (g_vertexCount + 6 > kMaxVertices)
            return;

        Vertex* v = &g_vertices[g_vertexCount];
        const float right = x + width;
        const float bottom = y + height;

        v[0].x = x;      v[0].y = y;      v[0].z = 0.0f; v[0].color = color;
        v[1].x = right;  v[1].y = y;      v[1].z = 0.0f; v[1].color = color;
        v[2].x = x;      v[2].y = bottom; v[2].z = 0.0f; v[2].color = color;
        v[3].x = right;  v[3].y = y;      v[3].z = 0.0f; v[3].color = color;
        v[4].x = right;  v[4].y = bottom; v[4].z = 0.0f; v[4].color = color;
        v[5].x = x;      v[5].y = bottom; v[5].z = 0.0f; v[5].color = color;

        g_vertexCount += 6;
    }

    void AddRect(const ui::Rect& rect)
    {
        if (rect.width <= 0 || rect.height <= 0)
            return;

        int thickness = rect.thickness;
        if (thickness <= 0)
            thickness = 1;
        if (thickness > rect.width)
            thickness = rect.width;
        if (thickness > rect.height)
            thickness = rect.height;

        const DWORD color = ToD3DColor(rect.color);
        const float x = (float)rect.x;
        const float y = (float)rect.y;
        const float w = (float)rect.width;
        const float h = (float)rect.height;
        const float t = (float)thickness;

        AddQuad(x, y, w, t, color);                 // top
        AddQuad(x, y + h - t, w, t, color);         // bottom
        AddQuad(x, y, t, h, color);                 // left
        AddQuad(x + w - t, y, t, h, color);         // right
    }

    void DrawTextRun(const ui::TextLine& line, float x, float y,
                     int scale, DWORD color)
    {
        const float pixel = (float)scale;
        const float advance = (float)(6 * scale);

        for (const char* p = line.text; *p != '\0'; ++p)
        {
            const unsigned char* glyph = ui::Glyph(*p);

            for (int row = 0; row < 7; ++row)
            {
                const unsigned char bits = glyph[row];
                int col = 0;

                while (col < 5)
                {
                    while (col < 5 && (bits & (1 << (4 - col))) == 0)
                        ++col;

                    const int start = col;

                    while (col < 5 && (bits & (1 << (4 - col))) != 0)
                        ++col;

                    const int run = col - start;
                    if (run > 0)
                    {
                        AddQuad(x + (float)(start * scale),
                                y + (float)(row * scale),
                                (float)(run * scale),
                                pixel,
                                color);
                    }
                }
            }

            x += advance;
        }
    }

    void DrawTextLine(const ui::TextLine& line)
    {
        int scale = line.scale;
        if (scale < 1)
            scale = 1;

        int shadow = scale / 2;
        if (shadow < 1)
            shadow = 1;

        DrawTextRun(line,
                    (float)(line.x + shadow),
                    (float)(line.y + shadow),
                    scale,
                    D3DCOLOR_XRGB(0, 0, 0));

        DrawTextRun(line,
                    (float)line.x,
                    (float)line.y,
                    scale,
                    ToD3DColor(line.color));
    }
}

namespace renderer
{
    bool Init(unsigned int width, unsigned int height)
    {
        g_width = width;
        g_height = height;

        g_d3d = Direct3DCreate9(D3D_SDK_VERSION);
        if (g_d3d == NULL)
        {
            XLOG_ERROR("Direct3DCreate9 failed");
            return false;
        }
        XLOG_INFO("Direct3DCreate9 OK");

        ZeroMemory(&g_presentParams, sizeof(g_presentParams));
        g_presentParams.BackBufferWidth = width;
        g_presentParams.BackBufferHeight = height;
        g_presentParams.BackBufferFormat = D3DFMT_A8R8G8B8;
        g_presentParams.FrontBufferFormat = D3DFMT_LE_X8R8G8B8;
        g_presentParams.BackBufferCount = 1;
        g_presentParams.MultiSampleType = D3DMULTISAMPLE_NONE;
        g_presentParams.MultiSampleQuality = 0;
        g_presentParams.EnableAutoDepthStencil = TRUE;
        g_presentParams.AutoDepthStencilFormat = D3DFMT_D24S8;
        g_presentParams.SwapEffect = D3DSWAPEFFECT_DISCARD;
        g_presentParams.PresentationInterval = D3DPRESENT_INTERVAL_ONE;

        HRESULT hr = g_d3d->CreateDevice(0,
                                         D3DDEVTYPE_HAL,
                                         NULL,
                                         D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                         &g_presentParams,
                                         &g_device);
        if (FAILED(hr))
        {
            XLOG_ERROR("CreateDevice failed hr=0x%08X", (unsigned int)hr);
            Shutdown();
            return false;
        }
        XLOG_INFO("CreateDevice OK, backbuffer %ux%u, format A8R8G8B8", width, height);

        ID3DXBuffer* code = NULL;
        ID3DXBuffer* errors = NULL;

        hr = D3DXCompileShader(g_vertexShaderSource,
                               (UINT)strlen(g_vertexShaderSource),
                               NULL, NULL, "main", "vs_2_0", 0,
                               &code, &errors, NULL);
        if (FAILED(hr))
        {
            LogCompileError("Vertex", errors);
            if (errors != NULL) errors->Release();
            if (code != NULL) code->Release();
            Shutdown();
            return false;
        }

        hr = g_device->CreateVertexShader((DWORD*)code->GetBufferPointer(),
                                          &g_vertexShader);
        code->Release();
        code = NULL;
        if (errors != NULL)
        {
            errors->Release();
            errors = NULL;
        }

        if (FAILED(hr))
        {
            XLOG_ERROR("CreateVertexShader failed hr=0x%08X", (unsigned int)hr);
            Shutdown();
            return false;
        }
        XLOG_INFO("Vertex shader compiled (vs_2_0)");

        hr = D3DXCompileShader(g_pixelShaderSource,
                               (UINT)strlen(g_pixelShaderSource),
                               NULL, NULL, "main", "ps_2_0", 0,
                               &code, &errors, NULL);
        if (FAILED(hr))
        {
            LogCompileError("Pixel", errors);
            if (errors != NULL) errors->Release();
            if (code != NULL) code->Release();
            Shutdown();
            return false;
        }

        hr = g_device->CreatePixelShader((DWORD*)code->GetBufferPointer(),
                                         &g_pixelShader);
        code->Release();
        code = NULL;
        if (errors != NULL)
        {
            errors->Release();
            errors = NULL;
        }

        if (FAILED(hr))
        {
            XLOG_ERROR("CreatePixelShader failed hr=0x%08X", (unsigned int)hr);
            Shutdown();
            return false;
        }
        XLOG_INFO("Pixel shader compiled (ps_2_0)");

        static const D3DVERTEXELEMENT9 elements[] =
        {
            { 0,  0, D3DDECLTYPE_FLOAT3,   D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
            { 0, 12, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR,    0 },
            D3DDECL_END()
        };

        hr = g_device->CreateVertexDeclaration(elements, &g_vertexDecl);
        if (FAILED(hr))
        {
            XLOG_ERROR("CreateVertexDeclaration failed hr=0x%08X", (unsigned int)hr);
            Shutdown();
            return false;
        }

        g_projection = XMMatrixOrthographicOffCenterLH(0.0f,
                                                       (FLOAT)width,
                                                       (FLOAT)height,
                                                       0.0f,
                                                       0.0f,
                                                       1.0f);

        static const D3DVERTEXELEMENT9 videoElements[] =
        {
            { 0,  0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT,
              D3DDECLUSAGE_POSITION, 0 },
            { 0, 12, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT,
              D3DDECLUSAGE_TEXCOORD, 0 },
            D3DDECL_END()
        };
        hr = g_device->CreateVertexDeclaration(videoElements, &g_videoDecl);
        if (FAILED(hr))
        {
            XLOG_ERROR("CreateVideoVertexDeclaration failed hr=0x%08X",
                       (unsigned int)hr);
            Shutdown();
            return false;
        }

        hr = D3DXCompileShader(g_videoVertexShaderSource,
                               (UINT)strlen(g_videoVertexShaderSource),
                               NULL, NULL, "main", "vs_2_0", 0,
                               &code, &errors, NULL);
        if (SUCCEEDED(hr))
            hr = g_device->CreateVertexShader((DWORD*)code->GetBufferPointer(),
                                              &g_videoVS);
        if (code != NULL) { code->Release(); code = NULL; }
        if (errors != NULL) { errors->Release(); errors = NULL; }
        if (FAILED(hr))
        {
            XLOG_ERROR("Video vertex shader failed hr=0x%08X", (unsigned int)hr);
            Shutdown();
            return false;
        }

        hr = D3DXCompileShader(g_videoPixelShaderSource,
                               (UINT)strlen(g_videoPixelShaderSource),
                               NULL, NULL, "main", "ps_2_0", 0,
                               &code, &errors, NULL);
        if (SUCCEEDED(hr))
            hr = g_device->CreatePixelShader((DWORD*)code->GetBufferPointer(),
                                             &g_videoPS);
        if (code != NULL) { code->Release(); code = NULL; }
        if (errors != NULL) { errors->Release(); errors = NULL; }
        if (FAILED(hr))
        {
            XLOG_ERROR("Video pixel shader failed hr=0x%08X", (unsigned int)hr);
            Shutdown();
            return false;
        }
        XLOG_INFO("Video textured quad shaders compiled");

        g_projection = XMMatrixOrthographicOffCenterLH(0.0f,
                                                       (FLOAT)width,
                                                       (FLOAT)height,
                                                       0.0f,
                                                       0.0f,
                                                       1.0f);

        XLOG_INFO("2D orthographic projection ready (%ux%u)", width, height);
        return true;
    }

    IDirect3DDevice9* Device()
    {
        return g_device;
    }

    const D3DPRESENT_PARAMETERS* PresentParams()
    {
        return &g_presentParams;
    }

    void SetVideoTexture(IDirect3DTexture9* texture, const RECT& dest)
    {
        g_videoTexture = texture;
        g_videoDest = dest;
    }

    void DrawVideoQuad()
    {
        if (g_device == NULL || g_videoTexture == NULL)
            return;
        const float x = (float)g_videoDest.left;
        const float y = (float)g_videoDest.top;
        const float w = (float)(g_videoDest.right - g_videoDest.left);
        const float h = (float)(g_videoDest.bottom - g_videoDest.top);
        if (w <= 0.0f || h <= 0.0f)
            return;

        struct VideoVertex
        {
            float x, y, z;
            float u, v;
        };
        VideoVertex quad[6] =
        {
            { x,     y,     0.0f, 0.0f, 0.0f },
            { x + w, y,     0.0f, 1.0f, 0.0f },
            { x,     y + h, 0.0f, 0.0f, 1.0f },
            { x + w, y,     0.0f, 1.0f, 0.0f },
            { x + w, y + h, 0.0f, 1.0f, 1.0f },
            { x,     y + h, 0.0f, 0.0f, 1.0f },
        };

        g_device->SetVertexDeclaration(g_videoDecl);
        g_device->SetVertexShader(g_videoVS);
        g_device->SetPixelShader(g_videoPS);
        g_device->SetVertexShaderConstantF(0, (FLOAT*)&g_projection, 4);
        g_device->SetTexture(0, g_videoTexture);
        g_device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, quad,
                                  sizeof(VideoVertex));
        g_device->SetTexture(0, NULL);

        g_device->SetVertexDeclaration(g_vertexDecl);
        g_device->SetVertexShader(g_vertexShader);
        g_device->SetPixelShader(g_pixelShader);
        g_device->SetVertexShaderConstantF(0, (FLOAT*)&g_projection, 4);
    }

    void RenderToBackBuffer(const ui::ScreenModel& model)
    {
        if (g_device == NULL)
            return;

        g_device->Clear(0, NULL,
                        D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL,
                        D3DCOLOR_XRGB(8, 12, 24),
                        1.0f,
                        0);

        if (FAILED(g_device->BeginScene()))
            return;

        g_device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        g_device->SetRenderState(D3DRS_ZENABLE, FALSE);
        g_device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        g_device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);

        g_device->SetVertexDeclaration(g_vertexDecl);
        g_device->SetVertexShader(g_vertexShader);
        g_device->SetPixelShader(g_pixelShader);
        g_device->SetVertexShaderConstantF(0, (FLOAT*)&g_projection, 4);

        // Video first, then the UI text on top.
        DrawVideoQuad();

        g_vertexCount = 0;

        for (int i = 0; i < model.rectCount; ++i)
            AddRect(model.rects[i]);

        for (int i = 0; i < model.lineCount; ++i)
            DrawTextLine(model.lines[i]);

        Flush();
        g_device->EndScene();
    }

    void Render(const ui::ScreenModel& model)
    {
        RenderToBackBuffer(model);
        if (g_device != NULL)
            g_device->Present(NULL, NULL, NULL, NULL);
    }

    // ---- P1 planar YUV420P playback -------------------------------------

    bool InitYuv(int srcWidth, int srcHeight, int frameCount)
    {
        if (g_device == NULL || srcWidth <= 0 || srcHeight <= 0)
            return false;
        if (frameCount < 3) frameCount = 3;
        if (frameCount > kMaxYuvFrames) frameCount = kMaxYuvFrames;
        ShutdownYuv();

        ID3DXBuffer* code = NULL;
        ID3DXBuffer* errors = NULL;
        HRESULT hr = D3DXCompileShader(g_yuvPixelShaderSource,
                                       (UINT)strlen(g_yuvPixelShaderSource),
                                       NULL, NULL, "main", "ps_2_0", 0,
                                       &code, &errors, NULL);
        if (FAILED(hr) || code == NULL)
        {
            LogCompileError("YUV pixel shader", errors);
            if (code != NULL) code->Release();
            if (errors != NULL) errors->Release();
            return false;
        }
        hr = g_device->CreatePixelShader((DWORD*)code->GetBufferPointer(),
                                         &g_yuvPS);
        code->Release();
        if (errors != NULL) errors->Release();
        if (FAILED(hr))
        {
            XLOG_ERROR("CreatePixelShader(YUV) failed hr=0x%08X",
                       (unsigned int)hr);
            return false;
        }

        g_yuvW = srcWidth;
        g_yuvH = srcHeight;
        g_yuvFrameCount = frameCount;
        const int cw = (srcWidth + 1) / 2;
        const int ch = (srcHeight + 1) / 2;
        for (int i = 0; i < frameCount; ++i)
        {
            g_yuvFence[i] = 0;
            for (int p = 0; p < 3; ++p)
            {
                g_yuvTex[i][p] = NULL;
                const int w = (p == 0) ? srcWidth : cw;
                const int h = (p == 0) ? srcHeight : ch;
                // D3DFMT_LIN_L8 is non-tiled and CPU-writable; the LIN bit
                // clears D3DFORMAT_TILED_MASK (d3d9types.h:1792,1826,1887).
                hr = g_device->CreateTexture((UINT)w, (UINT)h, 1, 0,
                                             D3DFMT_LIN_L8, D3DPOOL_MANAGED,
                                             &g_yuvTex[i][p], NULL);
                if (FAILED(hr))
                {
                    XLOG_ERROR("CreateTexture(YUV %d,%d) failed hr=0x%08X",
                               i, p, (unsigned int)hr);
                    ShutdownYuv();
                    return false;
                }
            }
        }
        XLOG_INFO("YUV ring ready: %d frames %dx%d chroma %dx%d %s",
                  frameCount, srcWidth, srcHeight, cw, ch, "D3DFMT_LIN_L8");
        return true;
    }

    bool LockYuv(int slot, D3DLOCKED_RECT& y, D3DLOCKED_RECT& u,
                 D3DLOCKED_RECT& v)
    {
        if (g_device == NULL || slot < 0 || slot >= g_yuvFrameCount ||
            g_yuvTex[slot][0] == NULL)
            return false;
        // The decode thread only ever writes a slot that the render thread
        // has released. Wait for the GPU fence from its previous presentation
        // before touching the pixels (InsertFence/BlockOnFence, d3d9.h:1984-1986).
        const DWORD fence = g_yuvFence[slot];
        if (fence != 0 && g_device->IsFencePending(fence))
            g_device->BlockOnFence(fence);
        D3DLOCKED_RECT* planes[3] = { &y, &u, &v };
        for (int p = 0; p < 3; ++p)
        {
            memset(planes[p], 0, sizeof(D3DLOCKED_RECT));
            if (FAILED(g_yuvTex[slot][p]->LockRect(0, planes[p], NULL, 0)))
            {
                for (int q = 0; q < p; ++q)
                    g_yuvTex[slot][q]->UnlockRect(0);
                return false;
            }
        }
        return true;
    }

    void UnlockYuv(int slot)
    {
        if (g_device == NULL || slot < 0 || slot >= g_yuvFrameCount) return;
        for (int p = 0; p < 3; ++p)
            if (g_yuvTex[slot][p] != NULL)
                g_yuvTex[slot][p]->UnlockRect(0);
    }

    void ReleaseYuv(int slot)
    {
        if (g_device == NULL || slot < 0 || slot >= g_yuvFrameCount) return;
        g_yuvFence[slot] = g_device->InsertFence();
    }

    void RenderYuv(const ui::ScreenModel& model, int slot, const RECT& dest,
                   const YuvConstants& c)
    {
        if (g_device == NULL || slot < 0 || slot >= g_yuvFrameCount ||
            g_yuvTex[slot][0] == NULL || g_yuvPS == NULL)
            return;

        g_device->Clear(0, NULL,
                        D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL,
                        D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
        if (FAILED(g_device->BeginScene())) return;
        g_device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        g_device->SetRenderState(D3DRS_ZENABLE, FALSE);
        g_device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        g_device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);

        const float x = (float)dest.left;
        const float y = (float)dest.top;
        const float w = (float)(dest.right - dest.left);
        const float h = (float)(dest.bottom - dest.top);
        struct VideoVertex { float x, y, z, u, v; };
        VideoVertex quad[6] =
        {
            { x,     y,     0.0f, 0.0f, 0.0f },
            { x + w, y,     0.0f, 1.0f, 0.0f },
            { x,     y + h, 0.0f, 0.0f, 1.0f },
            { x + w, y,     0.0f, 1.0f, 0.0f },
            { x + w, y + h, 0.0f, 1.0f, 1.0f },
            { x,     y + h, 0.0f, 0.0f, 1.0f },
        };

        g_device->SetVertexDeclaration(g_videoDecl);
        g_device->SetVertexShader(g_videoVS);
        g_device->SetPixelShader(g_yuvPS);
        g_device->SetVertexShaderConstantF(0, (FLOAT*)&g_projection, 4);
        const float p0[4] = { c.yOffset, c.yScale, c.cOffset, c.cScale };
        const float p1[4] = { c.krV, c.kgU, c.kgV, c.kbU };
        g_device->SetPixelShaderConstantF(0, p0, 1);
        g_device->SetPixelShaderConstantF(1, p1, 1);
        for (int s = 0; s < 3; ++s)
        {
            g_device->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            g_device->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            g_device->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            g_device->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            g_device->SetTexture(s, g_yuvTex[slot][s]);
        }
        g_device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, quad,
                                  sizeof(VideoVertex));
        for (int s = 0; s < 3; ++s) g_device->SetTexture(s, NULL);

        g_device->SetVertexDeclaration(g_vertexDecl);
        g_device->SetVertexShader(g_vertexShader);
        g_device->SetPixelShader(g_pixelShader);
        g_device->SetVertexShaderConstantF(0, (FLOAT*)&g_projection, 4);
        g_vertexCount = 0;
        for (int i = 0; i < model.rectCount; ++i) AddRect(model.rects[i]);
        for (int i = 0; i < model.lineCount; ++i) DrawTextLine(model.lines[i]);
        Flush();
        g_device->EndScene();
        g_device->Present(NULL, NULL, NULL, NULL);
        ReleaseYuv(slot);
    }

    void ShutdownYuv()
    {
        for (int i = 0; i < kMaxYuvFrames; ++i)
        {
            g_yuvFence[i] = 0;
            for (int p = 0; p < 3; ++p)
            {
                if (g_yuvTex[i][p] != NULL)
                {
                    g_yuvTex[i][p]->Release();
                    g_yuvTex[i][p] = NULL;
                }
            }
        }
        if (g_yuvPS != NULL)
        {
            g_yuvPS->Release();
            g_yuvPS = NULL;
        }
        g_yuvW = 0;
        g_yuvH = 0;
        g_yuvFrameCount = 0;
    }

    void Shutdown()
    {
        ShutdownYuv();
        g_videoTexture = NULL;

        if (g_videoDecl != NULL)
        {
            g_videoDecl->Release();
            g_videoDecl = NULL;
        }
        if (g_videoPS != NULL)
        {
            g_videoPS->Release();
            g_videoPS = NULL;
        }
        if (g_videoVS != NULL)
        {
            g_videoVS->Release();
            g_videoVS = NULL;
        }

        if (g_vertexDecl != NULL)
        {
            g_vertexDecl->Release();
            g_vertexDecl = NULL;
        }

        if (g_pixelShader != NULL)
        {
            g_pixelShader->Release();
            g_pixelShader = NULL;
        }

        if (g_vertexShader != NULL)
        {
            g_vertexShader->Release();
            g_vertexShader = NULL;
        }

        if (g_device != NULL)
        {
            g_device->Release();
            g_device = NULL;
        }

        if (g_d3d != NULL)
        {
            g_d3d->Release();
            g_d3d = NULL;
        }

        XLOG_INFO("Renderer shutdown complete");
    }
}
