// aspect.h - pure display-aspect and letterbox math (no XDK headers).
#ifndef XENONFIN_PLAYER_ASPECT_H
#define XENONFIN_PLAYER_ASPECT_H

namespace player
{
    struct Rect { int x, y, w, h; };

    struct AspectInfo
    {
        int darNum, darDen;   // reduced display aspect ratio
        Rect dest;            // picture destination inside the safe rect
        int barLeft, barTop, barRight, barBottom;
    };

    // Fits a srcW x srcH picture with sample aspect sarNum:sarDen inside safe.
    // Never stretches; dimensions are rounded down to even numbers so an
    // interlaced CRT never draws a 1-pixel line. Returns false for invalid input.
    bool ComputeAspect(int srcW, int srcH, int sarNum, int sarDen,
                       const Rect& safe, AspectInfo& out);
}

#endif // XENONFIN_PLAYER_ASPECT_H
