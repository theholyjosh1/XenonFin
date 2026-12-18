// net_job.h - background Jellyfin connection worker (platform layer).
//
// The render loop starts the worker once and polls a snapshot every frame, so
// no network call ever runs on the render/input thread. A retry wakes the same
// worker; every attempt reloads jellyfin.ini so the user can fix credentials
// without restarting the title.

#ifndef XENONFIN_PLATFORM_NET_JOB_H
#define XENONFIN_PLATFORM_NET_JOB_H

#include "api/jellyfin.h"

namespace net_job
{
    enum Stage
    {
        StageIdle = 0,
        StageReadingConfig,
        StageStartingNetwork,
        StageAuthenticating,
        StageLoadingLibraries,
        StageReady,
        StageFailed
    };

    struct Snapshot
    {
        int  stage;
        int  error;                 // jellyfin::Error when stage is Failed
        char detail[192];           // short status/error text
        char server[160];           // configured URL, never credentials
        char userName[64];          // config user, then the server's user name
        char libraryNames[jellyfin::kMaxLibraries][jellyfin::kMaxLibraryName];
        int  libraryCount;
        bool librariesTruncated;
        unsigned int attempt;
        unsigned int lastAttemptMs;
    };

    // Creates the worker thread and queues the first attempt.
    void Start();

    // Queues another attempt after a failure. Ignored while one is running.
    void Retry();

    // Copies the latest state for the render loop.
    void Poll(Snapshot& out);

    // Stops the worker, aborting an in-flight socket. Safe if never started.
    void Stop();

    const char* StageName(int stage);
}

#endif // XENONFIN_PLATFORM_NET_JOB_H
