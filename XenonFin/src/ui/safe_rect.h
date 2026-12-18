// safe_rect.h - portable safe-area model (UI layer).
//
// The safe area is described by four independent insets in pixels, measured
// from the 640x480 screen edges. The safe rectangle is what remains in the
// middle, and every UI element is laid out inside it.
//
// No XDK headers or types may appear in this file.

#ifndef XENONFIN_UI_SAFE_RECT_H
#define XENONFIN_UI_SAFE_RECT_H

namespace ui
{
    struct SafeInsets
    {
        int left;
        int top;
        int right;
        int bottom;
    };

    struct SafeRect
    {
        int x;
        int y;
        int w;
        int h;
    };

    enum SafeEdge
    {
        EdgeLeft   = 0,
        EdgeTop    = 1,
        EdgeRight  = 2,
        EdgeBottom = 3,
        EdgeCount  = 4
    };

    // Reference screen. The renderer is created at exactly this size.
    const int kScreenWidth  = 640;
    const int kScreenHeight = 480;

    // The rectangle may never be smaller than this, whatever the insets say.
    const int kMinSafeWidth  = 400;
    const int kMinSafeHeight = 300;

    // 5% of 640x480 each way.
    SafeInsets DefaultInsets();

    // Forces every inset into [0, max] and shrinks the larger side of each
    // axis until the rectangle is at least kMinSafeWidth x kMinSafeHeight.
    // The rectangle therefore always stays on screen.
    SafeInsets ClampInsets(const SafeInsets& insets,
                           int screenWidth,
                           int screenHeight);

    SafeRect SafeRectFromInsets(const SafeInsets& insets,
                                int screenWidth,
                                int screenHeight);

    SafeInsets InsetsFromRect(const SafeRect& rect,
                              int screenWidth,
                              int screenHeight);

    // Moves the rectangle by dx/dy pixels without changing its size, stopping
    // at the screen edges.
    SafeRect MoveSafeRect(const SafeRect& rect,
                          int dx,
                          int dy,
                          int screenWidth,
                          int screenHeight);

    // Adds delta pixels to one inset (positive grows that margin) and clamps.
    SafeInsets AdjustEdge(const SafeInsets& insets,
                          int edge,
                          int delta,
                          int screenWidth,
                          int screenHeight);

    bool InsetsEqual(const SafeInsets& a, const SafeInsets& b);

    const char* EdgeName(int edge);
}

#endif // XENONFIN_UI_SAFE_RECT_H
