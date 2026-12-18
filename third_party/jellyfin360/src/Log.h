#pragma once

// Timestamped log to the debug output and game:\jellyfin360.log.
namespace Log
{
    void Open( const char* path );
    void Write( const char* fmt, ... );

    // Also send each line over UDP (tools\loglisten.ps1). Call after the network is up.
    void SetRemote( const char* ip, int port );

    // XenonFin: longest file append (ms, incl. lock wait) since the last call.
    unsigned long TakeMaxIoMs();

    // XenonFin: lines are written by a background thread; Flush() writes the
    // pending lines now (call before leaving the app).
    void Flush();
}
