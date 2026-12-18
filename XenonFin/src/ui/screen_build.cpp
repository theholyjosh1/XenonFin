// screen_build.cpp - shared helpers for the portable screen descriptions.

#include "screen_model.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace ui
{
    int TextWidth(const char* text, int scale)
    {
        if (text == NULL)
            return 0;

        if (scale < 1)
            scale = 1;

        return (int)strlen(text) * 6 * scale;
    }

    void AddText(ScreenModel& out, int x, int y, int scale,
                 unsigned int color, const char* fmt, ...)
    {
        if (out.lineCount >= kMaxTextLines)
            return;

        if (scale < 1)
            scale = 1;

        TextLine& line = out.lines[out.lineCount];
        va_list args;
        va_start(args, fmt);
        _vsnprintf(line.text, sizeof(line.text) - 1, fmt, args);
        va_end(args);
        line.text[sizeof(line.text) - 1] = '\0';

        line.x = x;
        line.y = y;
        line.scale = scale;
        line.color = color;
        ++out.lineCount;
    }

    void AddTextFitted(ScreenModel& out, int x, int y, int desiredScale,
                       unsigned int color, int maxWidth, const char* fmt, ...)
    {
        char buffer[96];
        va_list args;
        va_start(args, fmt);
        _vsnprintf(buffer, sizeof(buffer) - 1, fmt, args);
        va_end(args);
        buffer[sizeof(buffer) - 1] = '\0';

        int scale = desiredScale;
        if (scale < 1)
            scale = 1;
        while (scale > 1 && TextWidth(buffer, scale) > maxWidth)
            --scale;

        AddText(out, x, y, scale, color, "%s", buffer);
    }

    void AddBar(ScreenModel& out, int x, int y, int width, int height,
                unsigned int color)
    {
        if (out.rectCount >= kMaxRects)
            return;
        if (width <= 0 || height <= 0)
            return;

        Rect& rect = out.rects[out.rectCount++];
        rect.x = x;
        rect.y = y;
        rect.width = width;
        rect.height = height;
        rect.color = color;
        rect.thickness = (width < height) ? width : height;
    }

    void AddBox(ScreenModel& out, int x, int y, int width, int height,
                int thickness, unsigned int color)
    {
        if (out.rectCount >= kMaxRects)
            return;
        if (width <= 0 || height <= 0)
            return;
        if (thickness < 1)
            thickness = 1;

        Rect& rect = out.rects[out.rectCount++];
        rect.x = x;
        rect.y = y;
        rect.width = width;
        rect.height = height;
        rect.color = color;
        rect.thickness = thickness;
    }

    unsigned int StatusColor(const char* status)
    {
        if (status == NULL)
            return ColorGray;

        if (strncmp(status, "SAVED", 5) == 0 || strncmp(status, "LOADED", 6) == 0)
            return ColorGreen;
        if (strncmp(status, "SAVE FAILED", 11) == 0)
            return ColorRed;
        if (strncmp(status, "USING", 5) == 0)
            return ColorYellow;

        return ColorGray;
    }
}
