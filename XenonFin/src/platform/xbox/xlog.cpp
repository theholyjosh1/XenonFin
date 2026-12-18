// xlog.cpp - Xbox 360 debug logging implementation.
//
// The ring stores complete lines and Dump() emits one OutputDebugStringA call
// per line. The Phase 0 byte-granular ring made xbWatson show only the last
// message of a multi-line dump; one call per line matches how normal log lines
// are emitted and fixes that.
//
// Phase 1.2: the ring holds 192 lines (a full calibration session plus the exit
// lines) and Dump() is called on exit. If a session ever exceeds that, the
// oldest lines are overwritten, but the live output already carried them.

#include <xtl.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#include "xlog.h"
#include "api/log_line.h"

namespace
{
    const unsigned int kMaxLines = 192;
    const unsigned int kLineChars = 192;

    char         s_appName[32] = "XenonFin";
    char         s_lines[kMaxLines][kLineChars];
    unsigned int s_nextLine = 0;   // next slot to overwrite
    unsigned int s_lineCount = 0;  // valid lines, saturates at kMaxLines

    // Phase 2 logs from the network worker and the render loop at the same
    // time, so the ring needs a lock.
    CRITICAL_SECTION s_lock;
    bool s_lockInitialised = false;
    void (*s_fileSink)(const char* line) = NULL;

    void StoreLine(const char* line)
    {
        unsigned int i = 0;

        while (line[i] != '\0' && i + 1 < kLineChars)
        {
            s_lines[s_nextLine][i] = line[i];
            ++i;
        }
        s_lines[s_nextLine][i] = '\0';

        s_nextLine = (s_nextLine + 1) % kMaxLines;
        if (s_lineCount < kMaxLines)
            ++s_lineCount;
    }
}

namespace xlog
{
    void Init(const char* appName)
    {
        if (!s_lockInitialised)
        {
            InitializeCriticalSection(&s_lock);
            s_lockInitialised = true;
        }

        if (appName != NULL && appName[0] != '\0')
        {
            strncpy(s_appName, appName, sizeof(s_appName) - 1);
            s_appName[sizeof(s_appName) - 1] = '\0';
        }

        EnterCriticalSection(&s_lock);
        s_nextLine = 0;
        s_lineCount = 0;
        LeaveCriticalSection(&s_lock);

        OutputDebugStringA("\n");
        OutputDebugStringA("[XenonFin] debug log initialised\n");
    }

    void Print(const char* level, const char* fmt, ...)
    {
        char message[512];
        va_list args;

        va_start(args, fmt);
        int written = _vsnprintf(message, sizeof(message) - 1, fmt, args);
        va_end(args);

        if (written < 0)
            message[sizeof(message) - 1] = '\0';
        else
            message[written] = '\0';

        char line[576];
        line[0] = '\0';
        if (log_line::Format(line, sizeof(line), s_appName,
                             level ? level : "LOG",
                             (unsigned long)GetTickCount(), message) < 0)
        {
            // Never emit a truncated line to either sink.
            strcpy_s(line, sizeof(line), "[xlog] LOG LINE TOO LONG\n");
        }

        OutputDebugStringA(line);

        // Mirror every log line into the flushed file (if configured) so
        // network/Jellyfin failures are recorded even when no debug client
        // can read the debug channel.
        if (s_fileSink != NULL)
            s_fileSink(line);

        if (s_lockInitialised)
        {
            EnterCriticalSection(&s_lock);
            StoreLine(line);
            LeaveCriticalSection(&s_lock);
        }
        else
        {
            StoreLine(line);
        }
    }

    void SetFileSink(void (*sink)(const char* line))
    {
        s_fileSink = sink;
    }

    void Dump()
    {
        char marker[96];

        _snprintf(marker, sizeof(marker) - 1, "---- %s ring buffer begin ----\n",
                  s_appName);
        marker[sizeof(marker) - 1] = '\0';
        OutputDebugStringA(marker);

        if (s_lockInitialised)
            EnterCriticalSection(&s_lock);

        const unsigned int start = (s_lineCount == kMaxLines) ? s_nextLine : 0;

        for (unsigned int i = 0; i < s_lineCount; ++i)
        {
            // One call per stored line: xbWatson renders these exactly like the
            // live log lines instead of collapsing a multi-line packet.
            OutputDebugStringA(s_lines[(start + i) % kMaxLines]);
        }

        const unsigned int lineCount = s_lineCount;

        if (s_lockInitialised)
            LeaveCriticalSection(&s_lock);

        _snprintf(marker, sizeof(marker) - 1, "---- %s ring buffer end (%u lines) ----\n",
                  s_appName, lineCount);
        marker[sizeof(marker) - 1] = '\0';
        OutputDebugStringA(marker);
    }
}
