// screenshot.h - console frame capture via D3D Resolve into a linear texture.
#pragma once
#include <xtl.h>

namespace xfshot
{
    // Resolves render target 0 into a LIN_A8R8G8B8 texture and writes an
    // uncompressed 32-bit TGA to game:\shots\<name>.tga.
    // Returns true when a file was written. Set swapBytes from the T1 test.
    bool Capture(IDirect3DDevice9* device, int width, int height,
                 const char* name, bool swapBytes);
}
