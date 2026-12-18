// safe_rect.cpp - portable safe-area model (UI layer).
//
// Pure integer geometry: no XDK headers, no allocations.

#include "safe_rect.h"

namespace
{
    int ClampInt(int value, int low, int high)
    {
        if (value < low)
            return low;
        if (value > high)
            return high;
        return value;
    }

    // Shrinks one axis until the two insets leave at least minimum pixels.
    void ShrinkToFit(int& first, int& second, int maximum)
    {
        while (first + second > maximum && (first > 0 || second > 0))
        {
            if (first >= second && first > 0)
                --first;
            else if (second > 0)
                --second;
            else
                break;
        }
    }
}

namespace ui
{
    SafeInsets DefaultInsets()
    {
        SafeInsets insets;
        insets.left   = 32;
        insets.top    = 24;
        insets.right  = 32;
        insets.bottom = 24;
        return insets;
    }

    SafeInsets ClampInsets(const SafeInsets& insets,
                           int screenWidth,
                           int screenHeight)
    {
        const int maxHorizontal = screenWidth > kMinSafeWidth
                                ? screenWidth - kMinSafeWidth : 0;
        const int maxVertical   = screenHeight > kMinSafeHeight
                                ? screenHeight - kMinSafeHeight : 0;

        SafeInsets out;
        out.left   = ClampInt(insets.left,   0, maxHorizontal);
        out.top    = ClampInt(insets.top,    0, maxVertical);
        out.right  = ClampInt(insets.right,  0, maxHorizontal);
        out.bottom = ClampInt(insets.bottom, 0, maxVertical);

        ShrinkToFit(out.left, out.right, maxHorizontal);
        ShrinkToFit(out.top, out.bottom, maxVertical);
        return out;
    }

    SafeRect SafeRectFromInsets(const SafeInsets& insets,
                                int screenWidth,
                                int screenHeight)
    {
        const SafeInsets clamped = ClampInsets(insets, screenWidth, screenHeight);

        SafeRect rect;
        rect.x = clamped.left;
        rect.y = clamped.top;
        rect.w = screenWidth - clamped.left - clamped.right;
        rect.h = screenHeight - clamped.top - clamped.bottom;
        return rect;
    }

    SafeInsets InsetsFromRect(const SafeRect& rect,
                              int screenWidth,
                              int screenHeight)
    {
        SafeInsets insets;
        insets.left   = rect.x;
        insets.top    = rect.y;
        insets.right  = screenWidth - (rect.x + rect.w);
        insets.bottom = screenHeight - (rect.y + rect.h);
        return ClampInsets(insets, screenWidth, screenHeight);
    }

    SafeRect MoveSafeRect(const SafeRect& rect,
                          int dx,
                          int dy,
                          int screenWidth,
                          int screenHeight)
    {
        SafeRect out = rect;

        const int maxX = screenWidth  > rect.w ? screenWidth  - rect.w : 0;
        const int maxY = screenHeight > rect.h ? screenHeight - rect.h : 0;

        out.x = ClampInt(rect.x + dx, 0, maxX);
        out.y = ClampInt(rect.y + dy, 0, maxY);
        return out;
    }

    SafeInsets AdjustEdge(const SafeInsets& insets,
                          int edge,
                          int delta,
                          int screenWidth,
                          int screenHeight)
    {
        SafeInsets out = insets;

        switch (edge)
        {
        case EdgeLeft:   out.left   += delta; break;
        case EdgeTop:    out.top    += delta; break;
        case EdgeRight:  out.right  += delta; break;
        case EdgeBottom: out.bottom += delta; break;
        default: break;
        }

        return ClampInsets(out, screenWidth, screenHeight);
    }

    bool InsetsEqual(const SafeInsets& a, const SafeInsets& b)
    {
        return a.left == b.left && a.top == b.top &&
               a.right == b.right && a.bottom == b.bottom;
    }

    const char* EdgeName(int edge)
    {
        switch (edge)
        {
        case EdgeLeft:   return "LEFT";
        case EdgeTop:    return "TOP";
        case EdgeRight:  return "RIGHT";
        case EdgeBottom: return "BOTTOM";
        default:         return "?";
        }
    }
}
