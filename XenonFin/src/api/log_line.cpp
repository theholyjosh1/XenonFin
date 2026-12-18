// log_line.cpp - see log_line.h.

#include "log_line.h"

#include <stdio.h>
#include <string.h>

namespace log_line
{
    int Append(char* dst, int dstSize, const char* src)
    {
        if (dst == NULL || dstSize <= 0 || src == NULL)
            return -1;

        const int used = (int)strlen(dst);
        if (used >= dstSize - 1)
            return -1;

        const int length = (int)strlen(src);
        if (length > (dstSize - 1) - used)
            return -1;

        memcpy(dst + used, src, (size_t)length);
        dst[used + length] = '\0';
        return used + length;
    }

    int Format(char* dst, int dstSize, const char* app, const char* level,
               unsigned long tick, const char* message)
    {
        if (dst == NULL || dstSize <= 0)
            return -1;

        dst[0] = '\0';
        char part[48];

        if (Append(dst, dstSize, "[") < 0 ||
            Append(dst, dstSize, app != NULL ? app : "?") < 0 ||
            Append(dst, dstSize, "][") < 0 ||
            Append(dst, dstSize, level != NULL ? level : "LOG") < 0 ||
            Append(dst, dstSize, "][") < 0)
            return -1;

        _snprintf(part, sizeof(part) - 1, "%lu", tick);
        part[sizeof(part) - 1] = '\0';
        if (Append(dst, dstSize, part) < 0 ||
            Append(dst, dstSize, "] ") < 0 ||
            Append(dst, dstSize, message != NULL ? message : "") < 0 ||
            Append(dst, dstSize, "\n") < 0)
            return -1;

        return (int)strlen(dst);
    }
}
