// jellyfin.h - portable Jellyfin request builders, response parsers and client.
//
// Everything here is XDK-free and allocation-free: the platform layer performs
// the HTTP request and hands the decoded response back for parsing, so the
// whole protocol path can be unit-tested on the desktop.
//
// Verified against a live Jellyfin server and its source:
//   POST /Users/AuthenticateByName   body {"Username":"...","Pw":"..."}
//   GET  /UserViews?userId=<guid>    -> QueryResult<BaseItemDto> with Items[]
//   Authorization: MediaBrowser Client="...", Device="...", DeviceId="...",
//                  Version="..."  (and Token="..." once authenticated)
// The running server also accepts X-Emby-Authorization only when legacy
// authorization is enabled, so both headers are sent.

#ifndef XENONFIN_API_JELLYFIN_H
#define XENONFIN_API_JELLYFIN_H

#include "http_message.h"

namespace jellyfin
{
    enum Error
    {
        ErrorNone = 0,
        ErrorConfigMissing,
        ErrorConfigInvalid,
        ErrorBadUrl,
        ErrorHttpsUnsupported,
        ErrorNetworkNotReady,
        ErrorConnect,
        ErrorTimeout,
        ErrorHttpStatus,
        ErrorBadCredentials,
        ErrorParse,
        ErrorTooLarge,
        ErrorNoToken,
        ErrorRequestTooLong
    };

    const int kMaxLibraries   = 16;
    const int kMaxLibraryName = 64;
    const int kMaxLibraryId   = 64;
    const int kMaxItems       = 64;
    const int kMaxItemName    = 64;
    const int kMaxItemType    = 24;

    struct Config
    {
        char server[160];    // exactly what the ini said, for logging
        char host[80];       // host or dotted IP, no scheme
        int  port;
        char basePath[64];   // "" or "/prefix"
        char username[64];
        char password[96];   // memory only; never logged
        int  connectTimeoutMs; // 0 means the platform default; clamped by transport
    };

    struct Session
    {
        char accessToken[128];
        char userId[64];
        char userName[64];
    };

    struct Libraries
    {
        char names[kMaxLibraries][kMaxLibraryName];  // exactly as received
        char ids[kMaxLibraries][kMaxLibraryId];      // Jellyfin item GUIDs
        int  count;
        bool truncated;
    };

    // Generic child-item listing used for movies, series, seasons, episodes.
    struct Items
    {
        char names[kMaxItems][kMaxItemName];
        char ids[kMaxItems][kMaxLibraryId];
        char types[kMaxItems][kMaxItemType];   // Movie/Series/Season/Episode
        // Episodes only (empty / -1 otherwise): BaseItemDto SeriesName,
        // ParentIndexNumber (season) and IndexNumber (episode).
        char series[kMaxItems][kMaxItemName];
        int  season[kMaxItems];
        int  episode[kMaxItems];
        int  count;
        bool truncated;
    };

    // Identity sent in the authorization header.
    const char* ClientName();
    const char* DeviceName();
    const char* DeviceId();
    const char* ClientVersion();

    // Splits http://host[:port][/prefix]. https:// is rejected explicitly
    // because the console build has no TLS. Host names are allowed; the
    // platform layer resolves them through XNetDnsLookup.
    bool ParseServerUrl(const char* url, Config& config,
                        char* error, int errorSize);

    bool BuildAuthRequest(const Config& config, http::Request& out,
                          char* error, int errorSize);

    bool ParseAuthResponse(const http::Response& response, Session& out,
                           char* error, int errorSize);

    bool BuildViewsRequest(const Config& config, const Session& session,
                           http::Request& out, char* error, int errorSize);

    bool ParseViewsResponse(const http::Response& response, Libraries& out,
                            char* error, int errorSize);

    // GET /Items?userId=...&parentId=...&Fields=... - children of a library,
    // season or series. Verified path in Jellyfin 12.3's ItemsController.
    bool BuildItemsRequest(const Config& config, const Session& session,
                           const char* parentId, http::Request& out,
                           char* error, int errorSize);
    bool ParseItemsResponse(const http::Response& response, Items& out,
                            char* error, int errorSize);

    // GET /UserItems/Resume (Jellyfin 12.3 ItemsController.cs:921).
    bool BuildResumeRequest(const Config& config, const Session& session,
                            http::Request& out, char* error, int errorSize);

    // Short uppercase status text for the screen and logs.
    const char* ErrorText(int error);

    // The portable transport seam. The platform layer supplies a blocking
    // implementation; the desktop tests supply a fake that records requests
    // and returns canned responses.
    struct HttpTransport
    {
        virtual ~HttpTransport() {}
        virtual bool Perform(const http::Request& request,
                             http::Response& response,
                             char* error, int errorSize) = 0;
    };

    // Two-step flow used by the worker thread. Every call is synchronous; the
    // caller decides when to run it and what stage to publish meanwhile.
    struct Client
    {
        HttpTransport* transport;
        Config         config;
        Session        session;
        Libraries      libraries;
        int            lastError;
        char           lastDetail[128];

        Client();

        void SetError(int error, const char* detail);
        void ClearSession();

        bool Authenticate();
        bool FetchLibraries();
    };

    // Copies and uppercases for the display layer. ASCII only.
    void UppercaseCopy(char* dest, int destSize, const char* source);
}

#endif // XENONFIN_API_JELLYFIN_H
