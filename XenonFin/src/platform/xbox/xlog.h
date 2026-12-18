// xlog.h - Xbox 360 debug logging (platform layer).
//
// Writes every line to the xbdm debug channel with OutputDebugStringA and
// keeps a copy in a fixed-size in-memory ring buffer. No allocation, so it is
// safe to call from any phase of startup.
//
// This header is platform-specific. The portable API/UI layers must not
// include it directly; they receive a logging callback from the platform.

#ifndef XENONFIN_XLOG_H
#define XENONFIN_XLOG_H

namespace xlog
{
    // Must be called once before other functions. Safe to call again.
    void Init(const char* appName);

    // printf-style logging. Adds a timestamp and level prefix.
    void Print(const char* level, const char* fmt, ...);

    // Dumps the ring buffer to the debug channel. Useful when a debugger
    // attaches after startup.
    void Dump();

    // Optional sink for every formatted line (including the prefix). Used by
    // probes that must survive a debug-client freeze: they pass a function
    // that appends to a flushed file. Set to NULL to disable.
    void SetFileSink(void (*sink)(const char* line));

} // namespace xlog

#define XLOG_INFO(...)  ::xlog::Print("INFO",  __VA_ARGS__)
#define XLOG_WARN(...)  ::xlog::Print("WARN",  __VA_ARGS__)
#define XLOG_ERROR(...) ::xlog::Print("ERROR", __VA_ARGS__)

#endif // XENONFIN_XLOG_H
