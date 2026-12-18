#include <xtl.h>
#include <winsockx.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "Log.h"

// XenonFin change (2026-12-15): lines are buffered in memory and appended to
// the file by a writer thread every 250 ms (one open/append/close per batch).
// Reopening the file per line on the console HDD took 100-160 ms per line
// while the image disk cache was writing, which stalled the UI thread (log
// evidence "UI STALL ... log_io_max"). The file is still closed between
// batches, so FTP/xbcp can pull it while the app runs. Log::Flush() writes
// synchronously and is called before the app leaves (Guard.cpp).
namespace
{
    char             g_path[MAX_PATH] = "";
    CRITICAL_SECTION g_lock;       // protects g_pending
    CRITICAL_SECTION g_fileLock;   // serialises file appends
    SOCKET           g_udp = INVALID_SOCKET;
    sockaddr_in      g_remote;
    volatile DWORD   g_maxIoMs = 0;

    const int        PENDING_SIZE = 256 * 1024;
    char             g_pending[PENDING_SIZE];
    int              g_pendingLen = 0;
    char             g_batch[PENDING_SIZE];
    bool             g_threaded = false;

    // Appends everything pending to the file (called by the writer thread,
    // by Flush, or by Write when the buffer is full).
    void WritePending()
    {
        EnterCriticalSection( &g_fileLock );
        EnterCriticalSection( &g_lock );
        const int n = g_pendingLen;
        if( n )
            memcpy( g_batch, g_pending, n );
        g_pendingLen = 0;
        LeaveCriticalSection( &g_lock );
        if( n && g_path[0] )
        {
            const DWORD t0 = GetTickCount();
            FILE* f = fopen( g_path, "a" );
            if( f )
            {
                fwrite( g_batch, 1, n, f );
                fclose( f );
            }
            const DWORD dt = GetTickCount() - t0;
            if( dt > g_maxIoMs )
                g_maxIoMs = dt;
        }
        LeaveCriticalSection( &g_fileLock );
    }

    DWORD WINAPI Writer( LPVOID )
    {
        for( ;; )
        {
            Sleep( 250 );
            WritePending();
        }
    }
}

unsigned long Log::TakeMaxIoMs()
{
    const DWORD v = g_maxIoMs;
    g_maxIoMs = 0;
    return v;
}

void Log::Open( const char* path )
{
    InitializeCriticalSection( &g_lock );
    InitializeCriticalSection( &g_fileLock );
    strcpy_s( g_path, path );
    FILE* f = fopen( g_path, "w" );   // truncate the previous run's log
    if( f )
        fclose( f );
    // Hardware thread 5 (core 2) is not used by the player, image or API workers.
    HANDLE h = CreateThread( NULL, 16 * 1024, Writer, NULL, CREATE_SUSPENDED, NULL );
    if( h )
    {
        XSetThreadProcessor( h, 5 );
        ResumeThread( h );
        CloseHandle( h );
        g_threaded = true;
    }
}

void Log::Flush()
{
    if( g_path[0] )
        WritePending();
}

void Log::Write( const char* fmt, ... )
{
    char msg[1024];
    va_list args;
    va_start( args, fmt );
    vsnprintf_s( msg, sizeof( msg ), _TRUNCATE, fmt, args );
    va_end( args );

    char line[1100];
    sprintf_s( line, "[%8.3f] %s\n", GetTickCount() / 1000.0, msg );

    OutputDebugStringA( line );
    if( g_udp != INVALID_SOCKET )
        sendto( g_udp, line, (int)strlen( line ), 0, (sockaddr*)&g_remote, sizeof( g_remote ) );
    if( !g_path[0] )
        return;
    const int len = (int)strlen( line );
    bool full = false;
    EnterCriticalSection( &g_lock );
    if( g_pendingLen + len <= PENDING_SIZE )
    {
        memcpy( g_pending + g_pendingLen, line, len );
        g_pendingLen += len;
    }
    else
        full = true;
    LeaveCriticalSection( &g_lock );
    if( full || !g_threaded )
    {
        // Buffer full (or no writer thread): write now, then queue the line.
        WritePending();
        EnterCriticalSection( &g_lock );
        if( g_pendingLen + len <= PENDING_SIZE )
        {
            memcpy( g_pending + g_pendingLen, line, len );
            g_pendingLen += len;
        }
        LeaveCriticalSection( &g_lock );
        if( !g_threaded )
            WritePending();
    }
}

void Log::SetRemote( const char* ip, int port )
{
    SOCKET s = socket( AF_INET, SOCK_DGRAM, IPPROTO_UDP );
    if( s == INVALID_SOCKET )
        return;
    BOOL yes = TRUE;
    setsockopt( s, SOL_SOCKET, 0x5801, (const char*)&yes, sizeof( yes ) );   // allow plain UDP to the PC
    ZeroMemory( &g_remote, sizeof( g_remote ) );
    g_remote.sin_family = AF_INET;
    g_remote.sin_port = htons( (u_short)port );
    g_remote.sin_addr.s_addr = inet_addr( ip );
    g_udp = s;
    Write( "Remote log to %s:%d", ip, port );
}
