// config_text.cpp - portable parser for jellyfin.ini.

#include "config_text.h"

#include <string.h>

namespace
{
    bool IsSpace(char c)
    {
        return c == ' ' || c == '\t';
    }

    void SetError(char* error, int errorSize, const char* text)
    {
        if (error == 0 || errorSize <= 0)
            return;

        int i = 0;
        for (; text[i] != '\0' && i < errorSize - 1; ++i)
            error[i] = text[i];
        error[i] = '\0';
    }

    char Lower(char c)
    {
        if (c >= 'A' && c <= 'Z')
            return (char)(c - 'A' + 'a');
        return c;
    }

    bool KeyIs(const char* begin, const char* end, const char* name)
    {
        const int length = (int)(end - begin);
        const int expected = (int)strlen(name);
        if (length != expected)
            return false;

        for (int i = 0; i < length; ++i)
        {
            if (Lower(begin[i]) != name[i])
                return false;
        }
        return true;
    }

    // Copies [begin,end) into dest, stripping one pair of surrounding quotes.
    bool CopyValue(char* dest, int destSize, const char* begin, const char* end)
    {
        while (begin < end && IsSpace(*begin))
            ++begin;
        while (end > begin && IsSpace(end[-1]))
            --end;

        if (end - begin >= 2 && begin[0] == '"' && end[-1] == '"')
        {
            ++begin;
            --end;
        }

        const int length = (int)(end - begin);
        if (length >= destSize)
            return false;

        memcpy(dest, begin, (size_t)length);
        dest[length] = '\0';
        return true;
    }

    // Applies one connect_timeout_ms value. Invalid or out-of-range input is
    // reported through adjusted and clamped so the caller always has a usable
    // timeout.
    void ApplyTimeoutValue(const char* begin, const char* end,
                           int& timeoutMs, bool& specified, bool& adjusted)
    {
        specified = true;

        char value[16];
        if (!CopyValue(value, sizeof(value), begin, end) || value[0] == '\0')
        {
            adjusted = true;
            return;
        }

        int parsed = 0;
        for (int i = 0; value[i] != '\0'; ++i)
        {
            if (value[i] < '0' || value[i] > '9')
            {
                adjusted = true;
                return;
            }

            parsed = parsed * 10 + (value[i] - '0');
            if (parsed > config_text::kMaxConnectTimeoutMs)
            {
                parsed = config_text::kMaxConnectTimeoutMs;
                adjusted = true;
                break;
            }
        }

        if (parsed < config_text::kMinConnectTimeoutMs)
        {
            parsed = config_text::kMinConnectTimeoutMs;
            adjusted = true;
        }

        timeoutMs = parsed;
    }

    // Finds connect_timeout_ms without requiring the credential keys. This is
    // the same line syntax ParseJellyfin accepts, including the UTF-8 BOM.
    void ScanTimeout(const char* text, int& timeoutMs,
                     bool& specified, bool& adjusted)
    {
        timeoutMs = config_text::kDefaultConnectTimeoutMs;
        specified = false;
        adjusted = false;

        if (text == 0)
            return;

        const char* p = text;
        if (p[0] != '\0' && p[1] != '\0' && p[2] != '\0' &&
            (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB &&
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

            if (KeyIs(begin, keyEnd, "connect_timeout_ms") ||
                KeyIs(begin, keyEnd, "connecttimeoutms"))
            {
                ApplyTimeoutValue(equals + 1, end, timeoutMs,
                                  specified, adjusted);
            }
        }
    }
}

namespace config_text
{
    bool ParseJellyfin(const char* text, JellyfinFields& out,
                       char* error, int errorSize)
    {
        out.server[0] = '\0';
        out.username[0] = '\0';
        out.password[0] = '\0';
        ScanTimeout(text, out.connectTimeoutMs, out.timeoutSpecified,
                    out.timeoutAdjusted);

        if (error != 0 && errorSize > 0)
            error[0] = '\0';

        if (text == 0)
        {
            SetError(error, errorSize, "EMPTY FILE");
            return false;
        }

        const char* p = text;

        // Tolerate a UTF-8 BOM (Notepad). Short-circuit on the NUL terminator
        // so an empty file never reads past the string.
        if (p[0] != '\0' && p[1] != '\0' && p[2] != '\0' &&
            (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB &&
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
                continue; // line without '=' is ignored

            const char* keyEnd = equals;
            while (keyEnd > begin && IsSpace(keyEnd[-1]))
                --keyEnd;

            const char* valueBegin = equals + 1;
            const char* valueEnd = end;

            if (KeyIs(begin, keyEnd, "server") ||
                KeyIs(begin, keyEnd, "url") ||
                KeyIs(begin, keyEnd, "address"))
            {
                if (!CopyValue(out.server, sizeof(out.server),
                               valueBegin, valueEnd))
                {
                    SetError(error, errorSize, "SERVER VALUE TOO LONG");
                    return false;
                }
            }
            else if (KeyIs(begin, keyEnd, "username") ||
                     KeyIs(begin, keyEnd, "user"))
            {
                if (!CopyValue(out.username, sizeof(out.username),
                               valueBegin, valueEnd))
                {
                    SetError(error, errorSize, "USERNAME TOO LONG");
                    return false;
                }
            }
            else if (KeyIs(begin, keyEnd, "password") ||
                     KeyIs(begin, keyEnd, "pw"))
            {
                if (!CopyValue(out.password, sizeof(out.password),
                               valueBegin, valueEnd))
                {
                    SetError(error, errorSize, "PASSWORD TOO LONG");
                    return false;
                }
            }
        }

        if (out.server[0] == '\0')
        {
            SetError(error, errorSize, "MISSING SERVER");
            return false;
        }
        if (out.username[0] == '\0')
        {
            SetError(error, errorSize, "MISSING USERNAME");
            return false;
        }
        if (out.password[0] == '\0')
        {
            SetError(error, errorSize, "MISSING PASSWORD");
            return false;
        }

        if (error != 0 && errorSize > 0)
            error[errorSize - 1] = '\0';

        return true;
    }

    void ParseConnectTimeout(const char* text, int& timeoutMs,
                             bool& specified, bool& adjusted)
    {
        ScanTimeout(text, timeoutMs, specified, adjusted);
    }
}
