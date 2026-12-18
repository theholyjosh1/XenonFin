#ifndef XENONFIN_PLATFORM_RENDERER_H
#define XENONFIN_PLATFORM_RENDERER_H

#include "ui/screen_model.h"

#include <d3d9.h>

struct IDirect3DDevice9;

namespace renderer
{
    // Phase 3: the native media player needs the device we created in Init().
    IDirect3DDevice9* Device();
    const D3DPRESENT_PARAMETERS* PresentParams();

    // XAV probe: draws one video frame as a textured quad before the UI text.
    // The texture is borrowed for the duration of the next Render call.
    void SetVideoTexture(IDirect3DTexture9* texture, const RECT& dest);

    // Phase 3 P1: planar YUV420P playback. Three linear L8 textures per frame
    // slot (Y, U, V) with a CPU-writable lock and GPU fence ring.
    const int kMaxYuvFrames = 4;

    struct YuvConstants
    {
        float yOffset, yScale;   // luma: (Y - yOffset) * yScale
        float cOffset, cScale;   // chroma: (C - cOffset) * cScale
        float krV, kgU, kgV, kbU;
    };

    bool InitYuv(int srcWidth, int srcHeight, int frameCount);
    bool LockYuv(int slot, D3DLOCKED_RECT& y, D3DLOCKED_RECT& u,
                 D3DLOCKED_RECT& v);
    void UnlockYuv(int slot);
    void ReleaseYuv(int slot);       // insert a fence after the slot is drawn
    void ShutdownYuv();

    // Draws one YUV frame, then the UI, then presents. 'slot' must be locked
    // and filled by LockYuv/UnlockYuv before this call.
    void RenderYuv(const ui::ScreenModel& model, int slot, const RECT& dest,
                   const YuvConstants& constants);

    // Creates a 640x480-class D3D9 device and the 2D shader used for text and
    // rectangles. Returns false and logs the reason on failure.
    bool Init(unsigned int width, unsigned int height);

    // Draws one frame into the back buffer without presenting. Used by the
    // XAV probe, which must run XAVPostRender/XAVPreRender around Swap().
    void RenderToBackBuffer(const ui::ScreenModel& model);

    void Render(const ui::ScreenModel& model);
    void Shutdown();
}

#endif // XENONFIN_PLATFORM_RENDERER_H
