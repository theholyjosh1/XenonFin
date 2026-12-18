// settings_text.cpp - portable text format for the safe-area settings file.

#include "settings_text.h"

#include <stdio.h>
#include <string.h>

namespace
{
    bool IsSpace(char c)
    {
        return c == ' ' || c == '\t';
    }

    bool KeyIs(const char* begin, const char* end, const char* name)
    {
        const size_t length = (size_t)(end - begin);
        if (length != strlen(name))
            return false;

        for (size_t i = 0; i < length; ++i)
        {
            char a = begin[i];
            char b = name[i];
            if (a >= 'A' && a <= 'Z')
                a = (char)(a - 'A' + 'a');
            if (a != b)
                return false;
        }

        return true;
    }

    // Accepts an optional sign followed by digits only. Anything else (an
    // empty value, "abc", "12px", "") is rejected as corrupt.
    bool ParseValue(const char* begin, const char* end, int& out)
    {
        const char* p = begin;
        if (p == end)
            return false;

        bool negative = false;
        if (*p == '+')
            ++p;
        else if (*p == '-')
        {
            negative = true;
            ++p;
        }

        if (p == end)
            return false;

        int value = 0;
        for (; p != end; ++p)
        {
            if (*p < '0' || *p > '9')
                return false;
            value = value * 10 + (*p - '0');
            if (value > 100000)
                return false;
        }

        out = negative ? -value : value;
        return true;
    }
}

namespace ui
{
    bool ParseInsets(const char* text, SafeInsets& out)
    {
        if (text == NULL)
            return false;

        SafeInsets parsed;
        parsed.left = 0;
        parsed.top = 0;
        parsed.right = 0;
        parsed.bottom = 0;

        bool seenLeft = false;
        bool seenTop = false;
        bool seenRight = false;
        bool seenBottom = false;

        const char* p = text;

        // Tolerate a UTF-8 BOM: editing the file in Notepad may add one.
        if ((unsigned char)p[0] == 0xEF &&
            (unsigned char)p[1] == 0xBB &&
            (unsigned char)p[2] == 0xBF)
            p += 3;

        while (*p != '\0')
        {
            const char* lineEnd = p;
            while (*lineEnd != '\0' && *lineEnd != '\r' && *lineEnd != '\n')
                ++lineEnd;

            const char* begin = p;
            const char* end = lineEnd;
            while (begin < end && IsSpace(*begin))
                ++begin;
            while (end > begin && IsSpace(end[-1]))
                --end;

            p = lineEnd;
            while (*p == '\r' || *p == '\n')
                ++p;

            if (begin == end)
                continue;
            if (*begin == ';' || *begin == '#' || *begin == '[')
                continue;

            const char* equals = begin;
            while (equals < end && *equals != '=')
                ++equals;
            if (equals == end)
                continue;

            const char* keyEnd = equals;
            while (keyEnd > begin && IsSpace(keyEnd[-1]))
                --keyEnd;

            const char* valueBegin = equals + 1;
            const char* valueEnd = end;
            while (valueBegin < valueEnd && IsSpace(*valueBegin))
                ++valueBegin;
            while (valueEnd > valueBegin && IsSpace(valueEnd[-1]))
                --valueEnd;

            const bool isOurKey =
                KeyIs(begin, keyEnd, "left") || KeyIs(begin, keyEnd, "top") ||
                KeyIs(begin, keyEnd, "right") || KeyIs(begin, keyEnd, "bottom");

            int value = 0;
            const bool validValue = ParseValue(valueBegin, valueEnd, value);
            if (!validValue)
            {
                // A malformed value for one of our keys is a corrupt file.
                if (isOurKey)
                    return false;
                continue;
            }

            if (KeyIs(begin, keyEnd, "left"))
            {
                parsed.left = value;
                seenLeft = true;
            }
            else if (KeyIs(begin, keyEnd, "top"))
            {
                parsed.top = value;
                seenTop = true;
            }
            else if (KeyIs(begin, keyEnd, "right"))
            {
                parsed.right = value;
                seenRight = true;
            }
            else if (KeyIs(begin, keyEnd, "bottom"))
            {
                parsed.bottom = value;
                seenBottom = true;
            }
        }

        if (!seenLeft || !seenTop || !seenRight || !seenBottom)
            return false;

        out = parsed;
        return true;
    }

    bool FormatInsets(char* out, int outSize, const SafeInsets& insets)
    {
        if (out == NULL || outSize <= 0)
            return false;

        const int written = _snprintf(out, (size_t)outSize - 1,
            "; XenonFin settings\r\n"
            "; Safe area insets in pixels from the 640x480 screen edges.\r\n"
            "; Values are clamped on load: minimum area 400x300.\r\n"
            "; Written by the calibration screen; delete the file to reset.\r\n"
            "[settings]\r\n"
            "left=%d\r\n"
            "top=%d\r\n"
            "right=%d\r\n"
            "bottom=%d\r\n",
            insets.left, insets.top, insets.right, insets.bottom);

        if (written < 0 || written >= outSize - 1)
        {
            out[0] = '\0';
            return false;
        }

        out[written] = '\0';
        return true;
    }
}
