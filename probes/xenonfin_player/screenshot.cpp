// screenshot.cpp - Resolve -> LockRect -> TGA, all documented Xbox 360 APIs.
// D3DDevice::Resolve: d3d9.h:1947; D3DRESOLVE_RENDERTARGET0: d3d9types.h:207;
// GetFrontBuffer/Resolve sample: SDK Source\Samples\Graphics\AdvancedXAV.cpp:807-810.
#include <xtl.h>
#include <xgraphics.h>
#include <stdio.h>
#include <string.h>
#include "screenshot.h"
#include "Log.h"

namespace xfshot
{
    bool Capture(IDirect3DDevice9* device, int width, int height,
                 const char* name, bool swapBytes)
    {
        if (!device || !name || width <= 0 || height <= 0) return false;
        // 2026-12-15: resolving into a LIN texture still produced 32x32
        // tiled data (all captures smeared into 32-row bands). Resolve into
        // the normal tiled D3DFMT_A8R8G8B8 (d3d9types.h:1956) and untile on
        // the CPU with XGUntileSurface (xgraphics.h:840).
        IDirect3DTexture9* tex = NULL;
        if (FAILED(device->CreateTexture(width, height, 1, 0,
                                         D3DFMT_A8R8G8B8, 0 /*D3DPOOL_DEFAULT*/,
                                         &tex, NULL)))
        {
            Log::Write("SHOT CreateTexture failed");
            return false;
        }
        // Resolve is asynchronous: without this wait the capture contains a
        // partially rendered frame (the garble in earlier shots).
        // D3DDevice::BlockUntilIdle is documented at d3d9.h:1953.
        device->BlockUntilIdle();
        device->Resolve(D3DRESOLVE_RENDERTARGET0, NULL, tex, NULL, 0, 0,
                        NULL, 1.0f, 0, NULL);
        device->BlockUntilIdle();
        D3DLOCKED_RECT lr;
        memset(&lr, 0, sizeof(lr));
        if (FAILED(tex->LockRect(0, &lr, NULL, D3DLOCK_READONLY)))
        {
            Log::Write("SHOT LockRect failed");
            tex->Release();
            return false;
        }
        const UINT linPitch = (UINT)width * 4;
        unsigned char* linear = (unsigned char*)malloc((size_t)linPitch * height);
        if (!linear)
        {
            tex->UnlockRect(0);
            tex->Release();
            return false;
        }
        XGUntileSurface(linear, linPitch, NULL, lr.pBits, (UINT)width,
                        (UINT)height, NULL, 4);
        tex->UnlockRect(0);
        tex->Release();
        tex = NULL;
        // Test-folder root: ftp_tool.ps1 forbids subdirectory paths.
        char path[128];
        _snprintf(path, sizeof(path) - 1, "game:\\%s.tga", name);
        path[sizeof(path) - 1] = '\0';
        HANDLE f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE)
        {
            Log::Write("SHOT CreateFile failed: %s", path);
            free(linear);
            return false;
        }
        unsigned char header[18];
        memset(header, 0, sizeof(header));
        header[2] = 2;                       // uncompressed true-colour
        header[12] = (unsigned char)(width & 255);
        header[13] = (unsigned char)(width >> 8);
        header[14] = (unsigned char)(height & 255);
        header[15] = (unsigned char)(height >> 8);
        header[16] = 32;
        header[17] = 0x28;                   // top-left origin, 8 alpha bits
        DWORD written = 0;
        WriteFile(f, header, sizeof(header), &written, NULL);
        // TGA is BGRA. Write bytes explicitly so the PC reads it correctly.
        unsigned char* out = (unsigned char*)malloc((size_t)width * 4);
        for (int y = 0; y < height; ++y)
        {
            const unsigned char* row = linear + y * linPitch;
            for (int x = 0; x < width; ++x)
            {
                const unsigned char a = row[x*4+0];
                const unsigned char b = row[x*4+1];
                const unsigned char c = row[x*4+2];
                const unsigned char d = row[x*4+3];
                if (swapBytes) { out[x*4+0] = d; out[x*4+1] = c; out[x*4+2] = b; out[x*4+3] = a; }
                else           { out[x*4+0] = a; out[x*4+1] = b; out[x*4+2] = c; out[x*4+3] = d; }
            }
            WriteFile(f, out, (DWORD)(width * 4), &written, NULL);
        }
        free(out);
        free(linear);
        FlushFileBuffers(f);
        CloseHandle(f);
        Log::Write("SHOT wrote %s %dx%d swap=%d", path, width, height,
                   swapBytes ? 1 : 0);
        return true;
    }
}
