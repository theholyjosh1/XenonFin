// aspect.cpp - see aspect.h. Pure C++03, unit-tested on desktop.
#include "aspect.h"

namespace player
{
    namespace
    {
        int Gcd(int a, int b)
        {
            while (b != 0) { const int t = a % b; a = b; b = t; }
            return a < 0 ? -a : a;
        }
    }

    bool ComputeAspect(int srcW, int srcH, int sarNum, int sarDen,
                       const Rect& safe, AspectInfo& out)
    {
        if (srcW <= 0 || srcH <= 0 || safe.w <= 0 || safe.h <= 0)
            return false;
        if (sarNum <= 0) sarNum = 1;
        if (sarDen <= 0) sarDen = 1;

        long long num = (long long)srcW * sarNum;
        long long den = (long long)srcH * sarDen;
        const int g = Gcd((int)num, (int)den);
        if (g > 1) { num /= g; den /= g; }
        out.darNum = (int)num;
        out.darDen = (int)den;

        double scale = (double)safe.h / (double)den;
        const double scaleW = (double)safe.w / (double)num;
        if (scaleW < scale) scale = scaleW;

        int w = (int)(num * scale + 0.5);
        int h = (int)(den * scale + 0.5);
        if (w > safe.w) w = safe.w;
        if (h > safe.h) h = safe.h;
        w -= w & 1;   // even dimensions: no 1-pixel lines on an interlaced CRT
        h -= h & 1;
        if (w < 2 || h < 2) return false;

        out.dest.w = w;
        out.dest.h = h;
        out.dest.x = safe.x + (safe.w - w) / 2;
        out.dest.y = safe.y + (safe.h - h) / 2;
        out.barLeft   = out.dest.x - safe.x;
        out.barTop    = out.dest.y - safe.y;
        out.barRight  = (safe.x + safe.w) - (out.dest.x + out.dest.w);
        out.barBottom = (safe.y + safe.h) - (out.dest.y + out.dest.h);
        return true;
    }
}
