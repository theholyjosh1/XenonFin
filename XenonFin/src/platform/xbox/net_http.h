// net_http.h - plain HTTP/1.1 transport for the Xbox 360 (platform layer).
//
// Startup follows Samples\Online\HttpSocket\HttpSocket.cpp:566-602:
//   XNetStartup(XNetStartupParams) with XNET_STARTUP_BYPASS_SECURITY, then
//   WSAStartup(MAKEWORD(2,2)).
// The header for XNET_STARTUP_BYPASS_SECURITY says the flag is silently
// ignored by the secure (retail) library, so the *effective* startup params are
// read back with XNetGetOpt(XNET_OPTID_STARTUP_PARAMS) and logged.
// Socket shape (TCP, connect, send, recv) follows Samples\Online\HttpSocket\
// HttpClient.cpp:27-128. DNS uses XNetDnsLookup, as that sample does.
//
// All calls are blocking and are meant to run on the network worker thread.
// Abort() may be called from the render loop; it closes the active socket so
// a blocked recv/wait returns and the worker can stop.

#ifndef XENONFIN_PLATFORM_NET_HTTP_H
#define XENONFIN_PLATFORM_NET_HTTP_H

#include "api/http_message.h"

namespace net_http
{
    const int kDefaultConnectTimeoutMs = 10000;
    const int kMinConnectTimeoutMs     = 1000;
    const int kMaxConnectTimeoutMs     = 30000;

    // Detailed result of one connect attempt. Used by Perform() and by the
    // Phase 2.1 probe XEXs so a timeout can be attributed to a step.
    struct ConnectReport
    {
        bool         ok;
        bool         blocking;
        char         addressText[32];   // dotted decimal
        char         sockaddrText[96];  // "family=AF_INET(2) port=8096 (0x1FA0) addr=... hex=..."
        unsigned char sockaddrBytes[16]; // exact bytes handed to connect()
        int          connectResult;     // 0 or SOCKET_ERROR
        int          connectError;      // WSAGetLastError value
        int          selectResult;      // -1 when select was not used
        bool         writeReady;
        bool         errorReady;
        int          getpeernameResult;
        int          getpeernameError;
        char         peerText[40];
        unsigned int elapsedMs;
        unsigned int connectMs;
        unsigned int selectMs;
        unsigned int getpeernameMs;
        unsigned int txFramesBefore;
        unsigned int txFramesAfter;
        unsigned int rxFramesBefore;
        unsigned int rxFramesAfter;
        char         detail[96];        // short uppercase reason or "OK"
    };

    // Loads the secure network library and Winsock. Idempotent; a failed call
    // can be retried. detail receives an uppercase reason on failure.
    bool Startup(char* detail, int detailSize);

    // Checks the Ethernet link and waits (bounded) for an IP address.
    bool CheckReady(char* detail, int detailSize);

    // Closes the active socket, if any. Safe from another thread.
    void Abort();

    // One request/response exchange. The response body is capped by
    // http::kMaxBody; the raw wire data is capped by the platform layer.
    // connectTimeoutMs is clamped to [kMinConnectTimeoutMs, kMaxConnectTimeoutMs].
    bool Perform(const http::Request& request, http::Response& response,
                 char* error, int errorSize,
                 int connectTimeoutMs = kDefaultConnectTimeoutMs);

    // Phase 2.1 diagnostic: resolve host, build the sockaddr_in, then connect
    // either non-blocking (select on write+except) or with a blocking connect
    // on a helper thread bounded by timeoutMs. The connection is closed again
    // before returning; report describes every step.
    bool ProbeConnect(const char* host, int port, int timeoutMs, bool blocking,
                      ConnectReport& report);

    void Shutdown();
}

#endif // XENONFIN_PLATFORM_NET_HTTP_H
