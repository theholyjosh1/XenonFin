// net_job.cpp - background Jellyfin connection worker (platform layer).
//
// One persistent thread waits for a wake event, then runs a full attempt:
// read jellyfin.ini, start the network stack, wait for the link/IP, POST
// /Users/AuthenticateByName and GET /UserViews. State is published under a
// critical section and polled by the render loop, so drawing never waits on a
// socket. Abort()/Stop() close the active socket to unblock recv.

#include <xtl.h>

#include <stdio.h>
#include <string.h>

#include "api/jellyfin.h"
#include "jellyfin_file.h"
#include "net_http.h"
#include "net_job.h"
#include "xlog.h"

#include "api/config_text.h"

namespace
{
    struct Context
    {
        CRITICAL_SECTION  lock;
        HANDLE            wake;
        HANDLE            thread;
        DWORD             threadId;
        volatile LONG     stop;
        jellyfin::Client  client;
        net_job::Snapshot snapshot;
    };

    Context* g_context = NULL;
    char g_startFailure[128] = "";

    struct PlatformTransport : public jellyfin::HttpTransport
    {
        explicit PlatformTransport(int connectTimeoutMs)
            : connectTimeoutMs_(connectTimeoutMs)
        {
        }

        bool Perform(const http::Request& request, http::Response& response,
                     char* error, int errorSize)
        {
            return net_http::Perform(request, response, error, errorSize,
                                     connectTimeoutMs_);
        }

    private:
        int connectTimeoutMs_;
    };

    void CopyText(char* dest, int destSize, const char* source)
    {
        if (dest == NULL || destSize <= 0)
            return;

        if (source == NULL)
        {
            dest[0] = '\0';
            return;
        }

        int i = 0;
        while (source[i] != '\0' && i < destSize - 1)
        {
            dest[i] = source[i];
            ++i;
        }
        dest[i] = '\0';
    }

    bool Stopping(Context& context)
    {
        return InterlockedCompareExchange(&context.stop, 0, 0) != 0;
    }

    void ResetState(Context& context)
    {
        EnterCriticalSection(&context.lock);
        net_job::Snapshot& snapshot = context.snapshot;
        snapshot.stage = net_job::StageReadingConfig;
        snapshot.error = jellyfin::ErrorNone;
        CopyText(snapshot.detail, sizeof(snapshot.detail), "READING JELLYFIN.INI");
        snapshot.server[0] = '\0';
        snapshot.userName[0] = '\0';
        snapshot.libraryCount = 0;
        snapshot.librariesTruncated = false;
        snapshot.lastAttemptMs = 0;
        ++snapshot.attempt;
        const unsigned int attempt = snapshot.attempt;
        LeaveCriticalSection(&context.lock);

        context.client.ClearSession();

        XLOG_INFO("Jellyfin attempt %u starting", attempt);
    }

    void PublishStage(Context& context, int stage, const char* detail)
    {
        EnterCriticalSection(&context.lock);
        context.snapshot.stage = stage;
        context.snapshot.error = jellyfin::ErrorNone;
        CopyText(context.snapshot.detail, sizeof(context.snapshot.detail), detail);
        LeaveCriticalSection(&context.lock);
    }

    void PublishIdentity(Context& context, const char* server, const char* userName)
    {
        EnterCriticalSection(&context.lock);
        CopyText(context.snapshot.server, sizeof(context.snapshot.server), server);
        CopyText(context.snapshot.userName, sizeof(context.snapshot.userName), userName);
        LeaveCriticalSection(&context.lock);
    }

    void PublishReady(Context& context, const jellyfin::Client& client,
                      const char* userName, unsigned int elapsedMs)
    {
        EnterCriticalSection(&context.lock);
        net_job::Snapshot& snapshot = context.snapshot;
        snapshot.stage = net_job::StageReady;
        snapshot.error = jellyfin::ErrorNone;
        CopyText(snapshot.detail, sizeof(snapshot.detail), "OK");
        snapshot.libraryCount = client.libraries.count;
        snapshot.librariesTruncated = client.libraries.truncated;
        for (int i = 0; i < client.libraries.count; ++i)
        {
            CopyText(snapshot.libraryNames[i],
                     jellyfin::kMaxLibraryName,
                     client.libraries.names[i]);
        }
        CopyText(snapshot.userName, sizeof(snapshot.userName), userName);
        snapshot.lastAttemptMs = elapsedMs;
        LeaveCriticalSection(&context.lock);
    }

    void PublishFailure(Context& context, int error, const char* detail,
                        unsigned int elapsedMs)
    {
        EnterCriticalSection(&context.lock);
        context.snapshot.stage = net_job::StageFailed;
        context.snapshot.error = error;
        CopyText(context.snapshot.detail, sizeof(context.snapshot.detail),
                 detail != NULL && detail[0] != '\0'
                     ? detail : jellyfin::ErrorText(error));
        context.snapshot.lastAttemptMs = elapsedMs;
        LeaveCriticalSection(&context.lock);
    }

    void Fail(Context& context, int error, const char* detail,
              unsigned int elapsedMs)
    {
        PublishFailure(context, error, detail, elapsedMs);
        XLOG_WARN("Jellyfin attempt failed after %u ms: %s (error=%d)",
                  elapsedMs, detail != NULL ? detail : "(none)", error);
    }

    void RunAttempt(Context& context)
    {
        const DWORD attemptStart = GetTickCount();
        ResetState(context);

        if (Stopping(context))
            return;

        config_text::JellyfinFields fields;
        memset(&fields, 0, sizeof(fields));

        const jellyfin_file::LoadReport report = jellyfin_file::Load(fields);
        if (report.status != jellyfin_file::LoadStatusLoaded)
        {
            int error = jellyfin::ErrorConfigInvalid;
            char detail[192];

            if (report.status == jellyfin_file::LoadStatusMissing)
            {
                error = jellyfin::ErrorConfigMissing;
                CopyText(detail, sizeof(detail),
                         "JELLYFIN.INI MISSING - COPY jellyfin.ini.example");
            }
            else
            {
                _snprintf(detail, sizeof(detail) - 1, "BAD JELLYFIN.INI: %s",
                          report.detail);
                detail[sizeof(detail) - 1] = '\0';
            }

            XLOG_WARN("Jellyfin config not loaded from %s (status=%d, detail='%s')",
                      report.path, report.status, report.detail);
            Fail(context, error, detail, GetTickCount() - attemptStart);
            return;
        }

        // Log the server and user only: the password never reaches the log.
        XLOG_INFO("Jellyfin config loaded from %s: server='%s', user='%s' "
                  "(password not logged)",
                  report.path, fields.server, fields.username);

        jellyfin::Config config;
        memset(&config, 0, sizeof(config));
        CopyText(config.server, sizeof(config.server), fields.server);
        CopyText(config.username, sizeof(config.username), fields.username);
        CopyText(config.password, sizeof(config.password), fields.password);

        char urlError[96];
        if (!jellyfin::ParseServerUrl(fields.server, config,
                                      urlError, sizeof(urlError)))
        {
            memset(&fields, 0, sizeof(fields));
            memset(config.password, 0, sizeof(config.password));
            XLOG_WARN("Jellyfin server URL rejected: %s", urlError);
            Fail(context, jellyfin::ErrorBadUrl, urlError,
                 GetTickCount() - attemptStart);
            return;
        }

        config.connectTimeoutMs = fields.connectTimeoutMs;

        XLOG_INFO("Jellyfin connect timeout: %d ms "
                  "(connect_timeout_ms specified=%d, adjusted=%d)",
                  config.connectTimeoutMs,
                  fields.timeoutSpecified ? 1 : 0,
                  fields.timeoutAdjusted ? 1 : 0);

        memset(&fields, 0, sizeof(fields));
        PublishIdentity(context, config.server, config.username);

        if (Stopping(context))
        {
            memset(config.password, 0, sizeof(config.password));
            return;
        }

        PublishStage(context, net_job::StageStartingNetwork, "CONNECTING");

        char netError[128];
        if (!net_http::Startup(netError, sizeof(netError)))
        {
            memset(config.password, 0, sizeof(config.password));
            XLOG_ERROR("Network startup failed: %s", netError);
            Fail(context, jellyfin::ErrorNetworkNotReady, netError,
                 GetTickCount() - attemptStart);
            return;
        }

        if (!net_http::CheckReady(netError, sizeof(netError)))
        {
            memset(config.password, 0, sizeof(config.password));
            Fail(context, jellyfin::ErrorNetworkNotReady, netError,
                 GetTickCount() - attemptStart);
            return;
        }

        if (Stopping(context))
        {
            memset(config.password, 0, sizeof(config.password));
            return;
        }

        PlatformTransport transport(config.connectTimeoutMs);
        context.client.transport = &transport;
        context.client.config = config;

        PublishStage(context, net_job::StageAuthenticating, "AUTHENTICATING");

        const DWORD authStart = GetTickCount();
        const bool authenticated = context.client.Authenticate();
        const DWORD authMs = GetTickCount() - authStart;

        // The password is no longer needed once a token exists.
        memset(config.password, 0, sizeof(config.password));
        memset(context.client.config.password, 0,
               sizeof(context.client.config.password));

        if (!authenticated)
        {
            Fail(context, context.client.lastError, context.client.lastDetail,
                 GetTickCount() - attemptStart);
            return;
        }

        char userName[64];
        CopyText(userName, sizeof(userName),
                 context.client.session.userName[0] != '\0'
                     ? context.client.session.userName
                     : config.username);

        XLOG_INFO("Authentication OK in %u ms as '%s' (token length %d, "
                  "not logged)",
                  (unsigned int)authMs, userName,
                  (int)strlen(context.client.session.accessToken));
        PublishIdentity(context, config.server, userName);

        if (Stopping(context))
            return;

        PublishStage(context, net_job::StageLoadingLibraries,
                     "LOADING LIBRARIES");

        const DWORD viewsStart = GetTickCount();
        const bool loaded = context.client.FetchLibraries();
        const DWORD viewsMs = GetTickCount() - viewsStart;

        if (!loaded)
        {
            Fail(context, context.client.lastError, context.client.lastDetail,
                 GetTickCount() - attemptStart);
            return;
        }

        XLOG_INFO("Libraries loaded in %u ms: %d (truncated=%d)",
                  (unsigned int)viewsMs,
                  context.client.libraries.count,
                  context.client.libraries.truncated ? 1 : 0);

        for (int i = 0; i < context.client.libraries.count; ++i)
        {
            XLOG_INFO("Library %d: '%s'",
                      i + 1, context.client.libraries.names[i]);
        }

        const unsigned int elapsed = GetTickCount() - attemptStart;
        PublishReady(context, context.client, userName, elapsed);
        XLOG_INFO("Jellyfin attempt %u OK in %u ms",
                  (unsigned int)context.snapshot.attempt,
                  (unsigned int)elapsed);
    }

    DWORD WINAPI ThreadMain(LPVOID parameter)
    {
        Context* context = (Context*)parameter;

        for (;;)
        {
            WaitForSingleObject(context->wake, INFINITE);
            if (Stopping(*context))
                break;

            RunAttempt(*context);

            if (Stopping(*context))
                break;
        }

        XLOG_INFO("Network worker thread exiting");
        return 0;
    }
}

namespace net_job
{
    const char* StageName(int stage)
    {
        switch (stage)
        {
        case StageIdle:             return "IDLE";
        case StageReadingConfig:    return "READING CONFIG";
        case StageStartingNetwork:  return "CONNECTING";
        case StageAuthenticating:   return "AUTHENTICATING";
        case StageLoadingLibraries: return "LOADING LIBRARIES";
        case StageReady:            return "READY";
        case StageFailed:           return "FAILED";
        default:                    return "UNKNOWN";
        }
    }

    void Start()
    {
        if (g_context != NULL)
            return;

        Context* context = new Context();
        if (context == NULL)
        {
            XLOG_ERROR("Network worker allocation failed");
            CopyText(g_startFailure, sizeof(g_startFailure),
                     "NETWORK WORKER ALLOC FAILED");
            return;
        }

        memset(&context->snapshot, 0, sizeof(context->snapshot));
        context->snapshot.stage = StageReadingConfig;
        CopyText(context->snapshot.detail, sizeof(context->snapshot.detail),
                 "STARTING");
        context->stop = 0;
        context->thread = NULL;
        context->threadId = 0;

        InitializeCriticalSection(&context->lock);

        context->wake = CreateEvent(NULL, FALSE, FALSE, NULL);
        if (context->wake == NULL)
        {
            XLOG_ERROR("Network worker event creation failed: %lu",
                       (unsigned long)GetLastError());
            CopyText(g_startFailure, sizeof(g_startFailure),
                     "NETWORK WORKER EVENT FAILED");
            DeleteCriticalSection(&context->lock);
            delete context;
            return;
        }

        // 512 KB: the JSON document itself is heap allocated, but the HTTP and
        // screen buffers still want more than the title default stack.
        context->thread = CreateThread(NULL, 512 * 1024, ThreadMain, context,
                                       0, &context->threadId);
        if (context->thread == NULL)
        {
            XLOG_ERROR("Network worker thread creation failed: %lu",
                       (unsigned long)GetLastError());
            CopyText(g_startFailure, sizeof(g_startFailure),
                     "NETWORK WORKER THREAD FAILED");
            CloseHandle(context->wake);
            DeleteCriticalSection(&context->lock);
            delete context;
            return;
        }

        g_startFailure[0] = '\0';
        g_context = context;
        XLOG_INFO("Network worker started (thread id %lu)",
                  (unsigned long)context->threadId);

        SetEvent(context->wake);
    }

    void Retry()
    {
        if (g_context == NULL)
        {
            if (g_startFailure[0] != '\0')
                Start();
            return;
        }

        bool allowed = false;
        EnterCriticalSection(&g_context->lock);
        allowed = (g_context->snapshot.stage == StageFailed ||
                   g_context->snapshot.stage == StageIdle);
        LeaveCriticalSection(&g_context->lock);

        if (!allowed)
            return;

        // Move out of Failed immediately so a second A press cannot queue a
        // duplicate attempt while the worker is starting.
        EnterCriticalSection(&g_context->lock);
        g_context->snapshot.stage = StageReadingConfig;
        CopyText(g_context->snapshot.detail,
                 sizeof(g_context->snapshot.detail), "RETRYING");
        LeaveCriticalSection(&g_context->lock);

        XLOG_INFO("Jellyfin retry requested");
        SetEvent(g_context->wake);
    }

    void Poll(Snapshot& out)
    {
        if (g_context == NULL)
        {
            memset(&out, 0, sizeof(out));
            if (g_startFailure[0] != '\0')
            {
                out.stage = StageFailed;
                out.error = jellyfin::ErrorNetworkNotReady;
                CopyText(out.detail, sizeof(out.detail), g_startFailure);
            }
            else
            {
                out.stage = StageIdle;
                CopyText(out.detail, sizeof(out.detail), "NETWORK NOT STARTED");
            }
            return;
        }

        EnterCriticalSection(&g_context->lock);
        out = g_context->snapshot;
        LeaveCriticalSection(&g_context->lock);
    }

    void Stop()
    {
        if (g_context == NULL)
            return;

        InterlockedExchange(&g_context->stop, 1);
        SetEvent(g_context->wake);
        net_http::Abort();

        const DWORD wait = WaitForSingleObject(g_context->thread, 10000);
        if (wait != WAIT_OBJECT_0)
        {
            XLOG_WARN("Network worker did not stop within 10 s; "
                      "leaving its memory allocated");
            return;
        }

        CloseHandle(g_context->thread);
        CloseHandle(g_context->wake);
        DeleteCriticalSection(&g_context->lock);

        net_http::Shutdown();

        delete g_context;
        g_context = NULL;
        XLOG_INFO("Network worker stopped");
    }
}
