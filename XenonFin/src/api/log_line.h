// log_line.h - portable, exact-length log line formatting.
//
// Used by xlog (debug channel + file sink) so the sink gets the same complete
// bytes as the debug output. No varargs and no XDK types, so the desktop test
// harness can exercise the exact production code.
//
// A previous Xbox-only regression truncated sink lines to a fixed length when
// the tick digit count changed. Appending by strlen (never by a stale count)
// is the fix.

#ifndef XENONFIN_API_LOG_LINE_H
#define XENONFIN_API_LOG_LINE_H

namespace log_line
{
    // Appends src to dst (NUL-terminated) using its exact length.
    // Returns the new length, or -1 if it would overflow dstSize.
    int Append(char* dst, int dstSize, const char* src);

    // Builds "[app][level][tick] message\n" in dst.
    // Returns the number of bytes written (excluding NUL), or -1 on overflow.
    int Format(char* dst, int dstSize, const char* app, const char* level,
               unsigned long tick, const char* message);
}

#endif // XENONFIN_API_LOG_LINE_H
