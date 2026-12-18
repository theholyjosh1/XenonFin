// net_http.cpp - plain HTTP/1.1 transport for the Xbox 360 (platform layer).
//
// SDK evidence for the calls used here (installed XDK 21256):
//   include\xbox\winsockx.h:1943        XNetStartup
//   include\xbox\winsockx.h:1748-1862   XNetStartupParams (cfgSizeOfStruct, cfgFlags)
//   include\xbox\winsockx.h:1714        XNET_STARTUP_BYPASS_SECURITY
//   include\xbox\winsockx.h:2021        XNetGetTitleXnAddr
//   include\xbox\winsockx.h:2032        XNetGetEthernetLinkStatus
//   include\xbox\winsockx.h:1979-1980   XNetDnsLookup / XNetDnsRelease
//   include\xbox\winsockx.h:2047        XNET_OPTID_STARTUP_PARAMS / XNetGetOpt
//   Samples\Online\HttpSocket\HttpSocket.cpp:566-602  startup sequence
//   Samples\Online\HttpSocket\HttpClient.cpp:27-128    TCP connect/send/recv
//
// The sockaddr_in is now built by the portable api/net_address.* module: the
// family is host order, the port and address are written explicitly as
// network-order bytes. This avoids relying on inet_addr/htons byte order and
// makes the exact 16 bytes visible in the log and testable on the PC.

#include <xtl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net_http.h"
#include "api/net_address.h"
#include "xlog.h"

namespace
{
    const int kMaxRawResponse = 131072;  // hard wire-level cap
    const int kMaxRequestWire = 4096;
    const int kDnsTimeoutMs = 5000;
    const int kSendTimeoutMs = 8000;
    const int kRecvTimeoutMs = 8000;
    const int kTotalTimeoutMs = 30000;

    // Xbox 360 (retail) encrypts traffic from a title to a LAN PC by default
    // and silently drops the replies while every call reports success. This
    // undocumented per-socket option disables that encryption. It is the
    // decisive difference from the XDK HttpSocket sample and from our Phase
    // 2.1 probes, which all timed out with zero frames leaving the console.
    // Butter and Jelly sets the same option on every socket.
    const int kSoUnencrypted = 0x5801;   // SOL_SOCKET, BOOL TRUE
    // winsockx.h has no SO_ERROR even though getsockopt answers it.
    const int kSoError = 0x1007;

    bool g_xnetStarted = false;
    bool g_wsaStarted = false;

    // The worker owns the socket; Abort() may steal it to unblock a wait.
    volatile LONG g_activeSocket = (LONG)INVALID_SOCKET;

    void SetActive(SOCKET socketValue)
    {
        InterlockedExchange(&g_activeSocket, (LONG)socketValue);
    }

    SOCKET TakeActive()
    {
        return (SOCKET)InterlockedExchange(&g_activeSocket, (LONG)INVALID_SOCKET);
    }

    void CloseActive()
    {
        const SOCKET socketValue = TakeActive();
        if (socketValue != INVALID_SOCKET)
        {
            shutdown(socketValue, SD_BOTH);
            closesocket(socketValue);
        }
    }

    void SetError(char* error, int errorSize, const char* text)
    {
        if (error == NULL || errorSize <= 0)
            return;

        int i = 0;
        for (; text[i] != '\0' && i < errorSize - 1; ++i)
            error[i] = text[i];
        error[i] = '\0';
    }

    void FormatError(char* error, int errorSize, const char* prefix, int code)
    {
        if (error == NULL || errorSize <= 0)
            return;
        _snprintf(error, (size_t)errorSize - 1, "%s %d", prefix, code);
        error[errorSize - 1] = '\0';
    }

    void AppendText(char* out, int outSize, const char* text)
    {
        if (out == NULL || outSize <= 0)
            return;
        const int used = (int)strlen(out);
        if (used >= outSize - 1)
            return;
        _snprintf(out + used, (size_t)(outSize - used), "%s", text);
        out[outSize - 1] = '\0';
    }

    int ClampTimeout(int timeoutMs)
    {
        if (timeoutMs <= 0)
            return net_http::kDefaultConnectTimeoutMs;
        if (timeoutMs < net_http::kMinConnectTimeoutMs)
            return net_http::kMinConnectTimeoutMs;
        if (timeoutMs > net_http::kMaxConnectTimeoutMs)
            return net_http::kMaxConnectTimeoutMs;
        return timeoutMs;
    }

    const char* WsaName(int code)
    {
        switch (code)
        {
        case 0:                    return "OK";
        case WSAEINTR:             return "WSAEINTR";
        case WSAEACCES:            return "WSAEACCES";
        case WSAEWOULDBLOCK:       return "WSAEWOULDBLOCK";
        case WSAEINPROGRESS:       return "WSAEINPROGRESS";
        case WSAEALREADY:          return "WSAEALREADY";
        case WSAENOTSOCK:          return "WSAENOTSOCK";
        case WSAENOTCONN:          return "WSAENOTCONN";
        case WSAESHUTDOWN:         return "WSAESHUTDOWN";
        case WSAECONNABORTED:      return "WSAECONNABORTED";
        case WSAHOST_NOT_FOUND:    return "WSAHOST_NOT_FOUND";
        case WSANO_DATA:           return "WSANO_DATA";
        case WSAEMSGSIZE:          return "WSAEMSGSIZE";
        case WSAEADDRINUSE:        return "WSAEADDRINUSE";
        case WSAEADDRNOTAVAIL:     return "WSAEADDRNOTAVAIL";
        case WSAENETDOWN:          return "WSAENETDOWN";
        case WSAENETUNREACH:       return "WSAENETUNREACH";
        case WSAECONNRESET:        return "WSAECONNRESET";
        case WSAENOBUFS:           return "WSAENOBUFS";
        case WSAEISCONN:           return "WSAEISCONN";
        case WSAETIMEDOUT:         return "WSAETIMEDOUT";
        case WSAECONNREFUSED:      return "WSAECONNREFUSED";
        case WSAEHOSTUNREACH:      return "WSAEHOSTUNREACH";
        default:                   return "WSA?";
        }
    }

    // Must be called on EVERY socket immediately after socket() and before
    // connect()/sendto(). Without it the retail XNet stack encrypts our
    // packets and discards the server's replies, so connect() never completes.
    bool MarkUnencrypted(SOCKET socketValue, char* error, int errorSize,
                         int& outError)
    {
        BOOL unencrypted = TRUE;
        const int result = setsockopt(socketValue, SOL_SOCKET, kSoUnencrypted,
                                      (const char*)&unencrypted,
                                      sizeof(unencrypted));
        const int err = (result == SOCKET_ERROR) ? WSAGetLastError() : 0;
        outError = err;
        XLOG_INFO("connect: setsockopt(SO_UNENCRYPTED=0x%04X, TRUE)=%d "
                  "err=%d(%s)", (unsigned int)kSoUnencrypted, result,
                  err, WsaName(err));
        if (result == SOCKET_ERROR)
            FormatError(error, errorSize, "SO_UNENCRYPTED", err);
        return result == 0;
    }

    // Pending connect result; winsockx.h does not define SO_ERROR but the
    // stack answers getsockopt for it (value confirmed by Butter and Jelly).
    int PendingSocketError(SOCKET socketValue)
    {
        int value = 0;
        int length = sizeof(value);
        if (getsockopt(socketValue, SOL_SOCKET, kSoError,
                       (char*)&value, &length) != 0)
            return 0;
        return value;
    }

    unsigned int NetworkToHost16(unsigned short value)
    {
        return ((unsigned int)(value & 0xFF) << 8) | (unsigned int)((value >> 8) & 0xFF);
    }

    void FormatSockaddrHex(const unsigned char* bytes, char* out, int outSize)
    {
        if (out == NULL || outSize <= 0)
            return;
        int used = 0;
        out[0] = '\0';
        for (int i = 0; i < net_address::kSockaddrBytes; ++i)
        {
            used += _snprintf(out + used, (size_t)(outSize - used),
                              "%02X%s", (unsigned int)bytes[i],
                              (i + 1 == net_address::kSockaddrBytes) ? "" : " ");
            if (used < 0 || used >= outSize)
            {
                out[outSize - 1] = '\0';
                return;
            }
        }
    }

    void LinkFlagsText(DWORD flags, char* out, int outSize)
    {
        out[0] = '\0';
        if (flags == 0)
        {
            AppendText(out, outSize, "none");
            return;
        }
        if (flags & XNET_ETHERNET_LINK_ACTIVE)      AppendText(out, outSize, "ACTIVE,");
        if (flags & XNET_ETHERNET_LINK_100MBPS)     AppendText(out, outSize, "100MBPS,");
        if (flags & XNET_ETHERNET_LINK_10MBPS)      AppendText(out, outSize, "10MBPS,");
        if (flags & XNET_ETHERNET_LINK_FULL_DUPLEX) AppendText(out, outSize, "FULL_DUPLEX,");
        if (flags & XNET_ETHERNET_LINK_HALF_DUPLEX) AppendText(out, outSize, "HALF_DUPLEX,");
        if (flags & XNET_ETHERNET_LINK_WIRELESS)    AppendText(out, outSize, "WIRELESS,");
        const int length = (int)strlen(out);
        if (length > 0 && out[length - 1] == ',')
            out[length - 1] = '\0';
    }

    void XnAddrFlagsText(DWORD flags, char* out, int outSize)
    {
        out[0] = '\0';
        if (flags == XNET_GET_XNADDR_PENDING)
        {
            AppendText(out, outSize, "PENDING");
            return;
        }
        if (flags & XNET_GET_XNADDR_NONE)         AppendText(out, outSize, "NONE,");
        if (flags & XNET_GET_XNADDR_ETHERNET)     AppendText(out, outSize, "ETHERNET,");
        if (flags & XNET_GET_XNADDR_STATIC)       AppendText(out, outSize, "STATIC,");
        if (flags & XNET_GET_XNADDR_DHCP)         AppendText(out, outSize, "DHCP,");
        if (flags & XNET_GET_XNADDR_PPPOE)        AppendText(out, outSize, "PPPOE,");
        if (flags & XNET_GET_XNADDR_GATEWAY)      AppendText(out, outSize, "GATEWAY,");
        if (flags & XNET_GET_XNADDR_DNS)          AppendText(out, outSize, "DNS,");
        if (flags & XNET_GET_XNADDR_ONLINE)       AppendText(out, outSize, "ONLINE,");
        if (flags & XNET_GET_XNADDR_TROUBLESHOOT) AppendText(out, outSize, "TROUBLESHOOT,");
        const int length = (int)strlen(out);
        if (length > 0 && out[length - 1] == ',')
            out[length - 1] = '\0';
        if (out[0] == '\0')
            AppendText(out, outSize, "UNKNOWN");
    }

    void StartupFlagsText(BYTE flags, char* out, int outSize)
    {
        out[0] = '\0';
        if (flags == 0)
        {
            AppendText(out, outSize, "none");
            return;
        }
        if (flags & XNET_STARTUP_BYPASS_SECURITY)          AppendText(out, outSize, "BYPASS_SECURITY,");
        if (flags & XNET_STARTUP_ALLOCATE_MAX_DGRAM_SOCKETS)  AppendText(out, outSize, "ALLOC_MAX_DGRAM,");
        if (flags & XNET_STARTUP_ALLOCATE_MAX_STREAM_SOCKETS) AppendText(out, outSize, "ALLOC_MAX_STREAM,");
        if (flags & XNET_STARTUP_DISABLE_PEER_ENCRYPTION)  AppendText(out, outSize, "DISABLE_PEER_ENCRYPTION,");
        const int length = (int)strlen(out);
        if (length > 0 && out[length - 1] == ',')
            out[length - 1] = '\0';
    }

    void FormatMac(const BYTE* mac, char* out, int outSize)
    {
        if (out == NULL || outSize <= 0)
            return;
        _snprintf(out, (size_t)outSize - 1, "%02X:%02X:%02X:%02X:%02X:%02X",
                  (unsigned int)mac[0], (unsigned int)mac[1],
                  (unsigned int)mac[2], (unsigned int)mac[3],
                  (unsigned int)mac[4], (unsigned int)mac[5]);
        out[outSize - 1] = '\0';
    }

    bool ReadOptDword(DWORD option, const char* name, DWORD& value)
    {
        value = 0;
        DWORD size = sizeof(value);
        const INT result = XNetGetOpt(option, (BYTE*)&value, &size);
        if (result != 0)
        {
            XLOG_WARN("XNetGetOpt(%s) failed: %d (size=%u)",
                      name, (int)result, (unsigned int)size);
            return false;
        }
        return true;
    }

    void LogFrameCounters(const char* label, unsigned int& tx, unsigned int& rx)
    {
        DWORD txFrames = 0;
        DWORD rxFrames = 0;
        ReadOptDword(XNET_OPTID_CALLER_XMIT_FRAMES, "CALLER_XMIT_FRAMES", txFrames);
        ReadOptDword(XNET_OPTID_CALLER_RECV_FRAMES, "CALLER_RECV_FRAMES", rxFrames);
        tx = (unsigned int)txFrames;
        rx = (unsigned int)rxFrames;
        XLOG_INFO("XNet caller frames %s: tx=%u rx=%u", label, tx, rx);
    }

    void LogStartupParams()
    {
        XNetStartupParams params;
        memset(&params, 0, sizeof(params));
        DWORD size = sizeof(params);
        const INT result = XNetGetOpt(XNET_OPTID_STARTUP_PARAMS,
                                      (BYTE*)&params, &size);
        if (result != 0)
        {
            XLOG_WARN("XNetGetOpt(STARTUP_PARAMS) failed: %d (size=%u); "
                      "the effective startup flags are unknown",
                      (int)result, (unsigned int)size);
            return;
        }

        char flags[96];
        StartupFlagsText(params.cfgFlags, flags, sizeof(flags));
        XLOG_INFO("XNet effective startup params: cfgSize=%u cfgFlags=0x%02X [%s] "
                  "maxDgram=%u maxStream=%u",
                  (unsigned int)params.cfgSizeOfStruct,
                  (unsigned int)params.cfgFlags, flags,
                  (unsigned int)params.cfgSockMaxDgramSockets,
                  (unsigned int)params.cfgSockMaxStreamSockets);

        if ((params.cfgFlags & XNET_STARTUP_BYPASS_SECURITY) == 0)
        {
            XLOG_WARN("XNET_STARTUP_BYPASS_SECURITY is NOT in effect. The retail "
                      "secure network library ignores it, so plain NC/PC hosts "
                      "may be unreachable even though XNetStartup returned 0.");
        }
    }

    // The resolved address is always four network-order bytes.
    bool Resolve(const char* host, unsigned char out[net_address::kIPv4Bytes],
                 char* error, int errorSize)
    {
        if (net_address::ParseIPv4(host, out))
        {
            char text[32];
            net_address::FormatIPv4(out, text, sizeof(text));
            XLOG_INFO("Resolve: '%s' is an IPv4 literal %s (no DNS)", host, text);
            return true;
        }

        const WSAEVENT event = WSACreateEvent();
        if (event == WSA_INVALID_EVENT)
        {
            FormatError(error, errorSize, "EVENT", WSAGetLastError());
            return false;
        }

        XNDNS* dns = NULL;
        const INT started = XNetDnsLookup(host, event, &dns);
        if (started != 0)
        {
            WSACloseEvent(event);
            FormatError(error, errorSize, "DNS", started);
            return false;
        }

        DWORD wait = WAIT_TIMEOUT;
        if (dns != NULL && dns->iStatus == WSAEINPROGRESS)
            wait = WaitForSingleObject(event, (DWORD)kDnsTimeoutMs);
        WSACloseEvent(event);

        if (dns == NULL)
        {
            SetError(error, errorSize, "DNS NO RESULT");
            return false;
        }

        if (dns->iStatus == WSAEINPROGRESS)
        {
            XNetDnsRelease(dns);
            SetError(error, errorSize, "TIMEOUT DNS");
            return false;
        }

        if (dns->iStatus != 0 || dns->cina <= 0)
        {
            const int code = dns->iStatus;
            XNetDnsRelease(dns);
            FormatError(error, errorSize, "DNS", code);
            return false;
        }

        // aina[] holds network-order addresses; copy the first four bytes.
        memcpy(out, &dns->aina[0].s_addr, net_address::kIPv4Bytes);
        XNetDnsRelease(dns);

        char printable[32];
        net_address::FormatIPv4(out, printable, sizeof(printable));
        XLOG_INFO("Resolve: DNS '%s' -> %s", host, printable);
        return true;
    }

    struct Target
    {
        sockaddr_in   addr;
        unsigned char bytes[net_address::kSockaddrBytes];
        char          addressText[32];
        char          sockaddrText[96];
        int           port;
    };

    bool BuildTarget(const unsigned char address[net_address::kIPv4Bytes],
                     int port, Target& out, char* error, int errorSize)
    {
        memset(&out, 0, sizeof(out));
        out.port = port;
        net_address::FormatIPv4(address, out.addressText,
                                sizeof(out.addressText));

        if (!net_address::BuildIPv4Bytes(address, port,
                                         net_address::HostIsBigEndian(),
                                         out.bytes))
        {
            SetError(error, errorSize, "BAD ADDRESS OR PORT");
            return false;
        }

        memcpy(&out.addr, out.bytes, sizeof(out.addr));

        char hex[80];
        FormatSockaddrHex(out.bytes, hex, sizeof(hex));
        _snprintf(out.sockaddrText, sizeof(out.sockaddrText) - 1,
                  "family=AF_INET(2) port=%d (0x%04X) addr=%s hex=%s",
                  port, (unsigned int)(port & 0xFFFF), out.addressText, hex);
        out.sockaddrText[sizeof(out.sockaddrText) - 1] = '\0';

        XLOG_INFO("Connect target: %s (host byte order=%s)",
                  out.sockaddrText,
                  net_address::HostIsBigEndian() ? "big-endian" : "little-endian");
        return true;
    }

    void FormatPeer(const sockaddr_in& peer, char* out, int outSize)
    {
        unsigned char bytes[net_address::kIPv4Bytes];
        memcpy(bytes, &peer.sin_addr.s_addr, net_address::kIPv4Bytes);
        char text[32];
        net_address::FormatIPv4(bytes, text, sizeof(text));
        _snprintf(out, (size_t)outSize - 1, "%s:%u", text,
                  NetworkToHost16(peer.sin_port));
        out[outSize - 1] = '\0';
    }

    // Non-blocking connect bounded by timeoutMs. The select set includes both
    // writefds (success) and exceptfds (failure, per the XDK select docs).
    bool ConnectNonBlocking(const Target& target, int timeoutMs,
                            net_http::ConnectReport& report,
                            SOCKET& outSocket)
    {
        outSocket = INVALID_SOCKET;
        report.ok = false;
        const DWORD start = GetTickCount();

        DWORD step = GetTickCount();
        const SOCKET socketValue = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        const int socketError = (socketValue == INVALID_SOCKET)
                                    ? WSAGetLastError() : 0;
        XLOG_INFO("connect: socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)=0x%08X "
                  "err=%d(%s) in %u ms",
                  (unsigned int)socketValue, socketError, WsaName(socketError),
                  (unsigned int)(GetTickCount() - step));
        if (socketValue == INVALID_SOCKET)
        {
            FormatError(report.detail, sizeof(report.detail), "SOCKET",
                        socketError);
            report.connectError = socketError;
            report.elapsedMs = GetTickCount() - start;
            return false;
        }

        SetActive(socketValue);

        int unencryptedError = 0;
        if (!MarkUnencrypted(socketValue, report.detail,
                             sizeof(report.detail), unencryptedError))
        {
            report.connectError = unencryptedError;
            report.elapsedMs = GetTickCount() - start;
            CloseActive();
            return false;
        }

        u_long nonBlocking = 1;
        step = GetTickCount();
        const int ioctlResult = ioctlsocket(socketValue, FIONBIO, &nonBlocking);
        const int ioctlError = (ioctlResult == SOCKET_ERROR)
                                   ? WSAGetLastError() : 0;
        XLOG_INFO("connect: ioctlsocket(FIONBIO, 1)=%d err=%d(%s) in %u ms",
                  ioctlResult, ioctlError, WsaName(ioctlError),
                  (unsigned int)(GetTickCount() - step));
        if (ioctlResult == SOCKET_ERROR)
        {
            FormatError(report.detail, sizeof(report.detail), "IOCTL",
                        ioctlError);
            report.connectError = ioctlError;
            report.elapsedMs = GetTickCount() - start;
            CloseActive();
            return false;
        }

        LogFrameCounters("before connect", report.txFramesBefore,
                         report.rxFramesBefore);

        step = GetTickCount();
        const int connectResult = connect(socketValue, (sockaddr*)&target.addr,
                                          sizeof(target.addr));
        const int connectError = (connectResult == SOCKET_ERROR)
                                     ? WSAGetLastError() : 0;
        report.connectResult = connectResult;
        report.connectError = connectError;
        report.connectMs = GetTickCount() - step;
        XLOG_INFO("connect: connect()=%d err=%d(%s) in %u ms",
                  connectResult, connectError, WsaName(connectError),
                  report.connectMs);

        if (connectResult == 0)
        {
            XLOG_INFO("connect: completed immediately (non-blocking connect)");
        }
        else if (connectError != WSAEWOULDBLOCK &&
                 connectError != WSAEINPROGRESS)
        {
            FormatError(report.detail, sizeof(report.detail), "CONNECT",
                        connectError);
            report.elapsedMs = GetTickCount() - start;
            CloseActive();
            return false;
        }
        else
        {
            fd_set writeSet;
            fd_set exceptSet;
            FD_ZERO(&writeSet);
            FD_ZERO(&exceptSet);
            FD_SET(socketValue, &writeSet);
            FD_SET(socketValue, &exceptSet);

            timeval timeout;
            timeout.tv_sec = timeoutMs / 1000;
            timeout.tv_usec = (timeoutMs % 1000) * 1000;

            step = GetTickCount();
            const int selected = select(0, NULL, &writeSet, &exceptSet,
                                        &timeout);
            report.selectResult = selected;
            report.selectMs = GetTickCount() - step;
            report.writeReady = (selected > 0) &&
                                (FD_ISSET(socketValue, &writeSet) != 0);
            report.errorReady = (selected > 0) &&
                                (FD_ISSET(socketValue, &exceptSet) != 0);
            const int lastErrorAtSelect = WSAGetLastError();
            XLOG_INFO("connect: select(write+except, %d ms)=%d err=%d(%s) "
                      "write=%d except=%d in %u ms",
                      timeoutMs, selected, lastErrorAtSelect,
                      WsaName(lastErrorAtSelect),
                      report.writeReady ? 1 : 0,
                      report.errorReady ? 1 : 0, report.selectMs);

            if (selected == SOCKET_ERROR)
            {
                FormatError(report.detail, sizeof(report.detail), "SELECT",
                            lastErrorAtSelect);
                report.connectError = lastErrorAtSelect;
                report.elapsedMs = GetTickCount() - start;
                CloseActive();
                return false;
            }

            // getpeername is the only completion check on Xbox 360 because
            // winsockx.h does not define SO_ERROR. It is also called after a
            // select timeout: the connection can complete at the boundary.
            sockaddr_in peer;
            int peerSize = sizeof(peer);
            memset(&peer, 0, sizeof(peer));
            step = GetTickCount();
            const int peerResult = getpeername(socketValue, (sockaddr*)&peer,
                                               &peerSize);
            const int peerError = (peerResult == SOCKET_ERROR)
                                      ? WSAGetLastError() : 0;
            report.getpeernameResult = peerResult;
            report.getpeernameError = peerError;
            report.getpeernameMs = GetTickCount() - step;
            if (peerResult == 0)
                FormatPeer(peer, report.peerText, sizeof(report.peerText));
            XLOG_INFO("connect: getpeername()=%d err=%d(%s) peer='%s' in %u ms",
                      peerResult, peerError, WsaName(peerError),
                      report.peerText, report.getpeernameMs);

            if (selected == 0)
            {
                if (peerResult == 0)
                {
                    XLOG_WARN("connect: select timed out after %d ms, but "
                              "getpeername succeeded; treating as connected",
                              timeoutMs);
                }
                else
                {
                    XLOG_WARN("connect: select timed out after %d ms; "
                              "last WSAGetLastError=%d(%s); getpeername "
                              "err=%d(%s)",
                              timeoutMs, lastErrorAtSelect,
                              WsaName(lastErrorAtSelect),
                              peerError, WsaName(peerError));
                    const int pendingError = PendingSocketError(socketValue);
                    XLOG_INFO("connect: pending SO_ERROR=%d(%s) at timeout",
                              pendingError, WsaName(pendingError));
                    SetError(report.detail, sizeof(report.detail),
                             "TIMEOUT CONNECT");
                    report.connectError = peerError != 0 ? peerError : lastErrorAtSelect;
                    report.elapsedMs = GetTickCount() - start;
                    CloseActive();
                    return false;
                }
            }
            else if (peerResult != 0)
            {
                FormatError(report.detail, sizeof(report.detail), "CONNECT",
                            peerError);
                report.connectError = peerError;
                report.elapsedMs = GetTickCount() - start;
                CloseActive();
                return false;
            }
            else if (report.errorReady && !report.writeReady)
            {
                // The XDK docs say a refused connect appears in both sets.
                // getpeername succeeded, so log the oddity and continue.
                XLOG_WARN("connect: exceptfds fired without writefds, but "
                          "getpeername succeeded; continuing");
            }
        }

        nonBlocking = 0;
        step = GetTickCount();
        const int restoreResult = ioctlsocket(socketValue, FIONBIO, &nonBlocking);
        const int restoreError = (restoreResult == SOCKET_ERROR)
                                     ? WSAGetLastError() : 0;
        XLOG_INFO("connect: ioctlsocket(FIONBIO, 0)=%d err=%d(%s) in %u ms",
                  restoreResult, restoreError, WsaName(restoreError),
                  (unsigned int)(GetTickCount() - step));
        if (restoreResult == SOCKET_ERROR)
        {
            FormatError(report.detail, sizeof(report.detail), "IOCTL",
                        restoreError);
            report.connectError = restoreError;
            report.elapsedMs = GetTickCount() - start;
            CloseActive();
            return false;
        }

        DWORD timeoutMsValue = (DWORD)kRecvTimeoutMs;
        const int recvOpt = setsockopt(socketValue, SOL_SOCKET, SO_RCVTIMEO,
                                       (const char*)&timeoutMsValue,
                                       sizeof(timeoutMsValue));
        timeoutMsValue = (DWORD)kSendTimeoutMs;
        const int sendOpt = setsockopt(socketValue, SOL_SOCKET, SO_SNDTIMEO,
                                       (const char*)&timeoutMsValue,
                                       sizeof(timeoutMsValue));
        XLOG_INFO("connect: setsockopt(SO_RCVTIMEO, %d)=%d "
                  "setsockopt(SO_SNDTIMEO, %d)=%d",
                  kRecvTimeoutMs, recvOpt, kSendTimeoutMs, sendOpt);

        LogFrameCounters("after connect", report.txFramesAfter,
                         report.rxFramesAfter);
        XLOG_INFO("connect: frame delta tx=%d rx=%d",
                  (int)(report.txFramesAfter - report.txFramesBefore),
                  (int)(report.rxFramesAfter - report.rxFramesBefore));

        report.ok = true;
        report.elapsedMs = GetTickCount() - start;
        SetError(report.detail, sizeof(report.detail), "OK");
        outSocket = socketValue;
        XLOG_INFO("connect: OK in %u ms (non-blocking)", report.elapsedMs);
        return true;
    }

    struct BlockingContext
    {
        SOCKET      socketValue;
        sockaddr_in target;
        HANDLE      done;
        int         result;
        int         error;
        DWORD       elapsedMs;
    };

    DWORD WINAPI BlockingConnectThread(LPVOID parameter)
    {
        BlockingContext* context = (BlockingContext*)parameter;
        const DWORD start = GetTickCount();
        const int result = connect(context->socketValue,
                                   (sockaddr*)&context->target,
                                   sizeof(context->target));
        context->error = (result == SOCKET_ERROR) ? WSAGetLastError() : 0;
        context->result = result;
        context->elapsedMs = GetTickCount() - start;
        SetEvent(context->done);
        return 0;
    }

    // Plain blocking connect executed on a helper thread. The caller bounds
    // the wait; on timeout the socket is shut down and closed.
    bool ConnectBlocking(const Target& target, int timeoutMs,
                         net_http::ConnectReport& report, SOCKET& outSocket)
    {
        outSocket = INVALID_SOCKET;
        report.ok = false;
        const DWORD start = GetTickCount();

        const SOCKET socketValue = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        const int socketError = (socketValue == INVALID_SOCKET)
                                    ? WSAGetLastError() : 0;
        XLOG_INFO("blocking connect: socket()=0x%08X err=%d(%s)",
                  (unsigned int)socketValue, socketError, WsaName(socketError));
        if (socketValue == INVALID_SOCKET)
        {
            FormatError(report.detail, sizeof(report.detail), "SOCKET",
                        socketError);
            report.connectError = socketError;
            report.elapsedMs = GetTickCount() - start;
            return false;
        }

        SetActive(socketValue);
        int unencryptedError = 0;
        if (!MarkUnencrypted(socketValue, report.detail,
                             sizeof(report.detail), unencryptedError))
        {
            report.connectError = unencryptedError;
            report.elapsedMs = GetTickCount() - start;
            CloseActive();
            return false;
        }
        LogFrameCounters("before blocking connect", report.txFramesBefore,
                         report.rxFramesBefore);

        BlockingContext* context = (BlockingContext*)malloc(sizeof(BlockingContext));
        if (context == NULL)
        {
            SetError(report.detail, sizeof(report.detail), "OUT OF MEMORY");
            report.elapsedMs = GetTickCount() - start;
            CloseActive();
            return false;
        }
        memset(context, 0, sizeof(*context));
        context->socketValue = socketValue;
        context->target = target.addr;
        context->done = CreateEvent(NULL, TRUE, FALSE, NULL);
        if (context->done == NULL)
        {
            FormatError(report.detail, sizeof(report.detail), "EVENT",
                        (int)GetLastError());
            report.elapsedMs = GetTickCount() - start;
            free(context);
            CloseActive();
            return false;
        }

        DWORD threadId = 0;
        HANDLE thread = CreateThread(NULL, 64 * 1024, BlockingConnectThread,
                                     context, 0, &threadId);
        if (thread == NULL)
        {
            FormatError(report.detail, sizeof(report.detail), "THREAD",
                        (int)GetLastError());
            report.elapsedMs = GetTickCount() - start;
            CloseHandle(context->done);
            free(context);
            CloseActive();
            return false;
        }

        XLOG_INFO("blocking connect: thread id=%u started, waiting %d ms",
                  (unsigned int)threadId, timeoutMs);
        const DWORD wait = WaitForSingleObject(context->done, (DWORD)timeoutMs);
        if (wait == WAIT_OBJECT_0)
        {
            report.connectResult = context->result;
            report.connectError = context->error;
            report.connectMs = context->elapsedMs;
            XLOG_INFO("blocking connect: connect()=%d err=%d(%s) in %u ms",
                      context->result, context->error,
                      WsaName(context->error), context->elapsedMs);

            WaitForSingleObject(thread, 1000);
            CloseHandle(thread);
            CloseHandle(context->done);

            if (context->result != 0)
            {
                FormatError(report.detail, sizeof(report.detail), "CONNECT",
                            context->error);
                report.elapsedMs = GetTickCount() - start;
                free(context);
                CloseActive();
                return false;
            }

            DWORD timeoutMsValue = (DWORD)kRecvTimeoutMs;
            setsockopt(socketValue, SOL_SOCKET, SO_RCVTIMEO,
                       (const char*)&timeoutMsValue, sizeof(timeoutMsValue));
            timeoutMsValue = (DWORD)kSendTimeoutMs;
            setsockopt(socketValue, SOL_SOCKET, SO_SNDTIMEO,
                       (const char*)&timeoutMsValue, sizeof(timeoutMsValue));

            LogFrameCounters("after blocking connect", report.txFramesAfter,
                             report.rxFramesAfter);
            XLOG_INFO("blocking connect: frame delta tx=%d rx=%d",
                      (int)(report.txFramesAfter - report.txFramesBefore),
                      (int)(report.rxFramesAfter - report.rxFramesBefore));

            free(context);
            report.ok = true;
            report.elapsedMs = GetTickCount() - start;
            SetError(report.detail, sizeof(report.detail), "OK");
            outSocket = socketValue;
            XLOG_INFO("blocking connect: OK in %u ms", report.elapsedMs);
            return true;
        }

        if (wait == WAIT_TIMEOUT)
        {
            XLOG_WARN("blocking connect: thread did not finish in %d ms; "
                      "shutting the socket down", timeoutMs);
            shutdown(socketValue, SD_BOTH);
            closesocket(socketValue);
            TakeActive();

            // Give the helper a moment to observe the close. If it is still
            // stuck, leave its context and handle alone rather than freeing
            // memory the thread may still touch.
            const DWORD second = WaitForSingleObject(thread, 500);
            if (second == WAIT_OBJECT_0)
            {
                XLOG_INFO("blocking connect: helper finished after shutdown "
                          "with result=%d err=%d(%s)",
                          context->result, context->error,
                          WsaName(context->error));
                CloseHandle(thread);
                CloseHandle(context->done);
                free(context);
            }
            else
            {
                XLOG_WARN("blocking connect: helper thread still blocked; "
                          "leaking its context until process exit");
                CloseHandle(thread);
            }

            SetError(report.detail, sizeof(report.detail), "TIMEOUT CONNECT");
            report.elapsedMs = GetTickCount() - start;
            return false;
        }

        FormatError(report.detail, sizeof(report.detail), "WAIT",
                    (int)GetLastError());
        report.elapsedMs = GetTickCount() - start;
        CloseHandle(thread);
        CloseHandle(context->done);
        free(context);
        CloseActive();
        return false;
    }

    bool SendAll(SOCKET socketValue, const char* data, int length,
                 char* error, int errorSize, int& sent)
    {
        sent = 0;
        const DWORD start = GetTickCount();

        while (sent < length)
        {
            const int result = send(socketValue, data + sent, length - sent, 0);
            if (result == SOCKET_ERROR)
            {
                const int sendError = WSAGetLastError();
                if (sendError == WSAETIMEDOUT)
                    SetError(error, errorSize, "TIMEOUT SEND");
                else
                    FormatError(error, errorSize, "SEND", sendError);
                return false;
            }

            if (result == 0)
            {
                SetError(error, errorSize, "SEND CLOSED");
                return false;
            }

            sent += result;

            if ((int)(GetTickCount() - start) > kTotalTimeoutMs)
            {
                SetError(error, errorSize, "TIMEOUT SEND");
                return false;
            }
        }

        return true;
    }

    bool ReceiveAll(SOCKET socketValue, char* buffer, int capacity,
                    int& received, char* error, int errorSize)
    {
        received = 0;
        const DWORD start = GetTickCount();

        for (;;)
        {
            if (received >= capacity)
            {
                SetError(error, errorSize, "RESPONSE TOO LARGE");
                return false;
            }

            // Belt and braces: SO_RCVTIMEO is set on the socket, and select
            // bounds a peer that never sends another byte even if the console
            // implementation ignores the socket option.
            fd_set readSet;
            FD_ZERO(&readSet);
            FD_SET(socketValue, &readSet);
            timeval timeout;
            timeout.tv_sec = kRecvTimeoutMs / 1000;
            timeout.tv_usec = 0;

            const int selected = select(0, &readSet, NULL, NULL, &timeout);
            if (selected == 0)
            {
                SetError(error, errorSize, "TIMEOUT RECV");
                return false;
            }
            if (selected == SOCKET_ERROR)
            {
                FormatError(error, errorSize, "SELECT", WSAGetLastError());
                return false;
            }

            const int result = recv(socketValue, buffer + received,
                                    capacity - received, 0);
            if (result == 0)
                return true; // peer closed after the complete response

            if (result == SOCKET_ERROR)
            {
                const int receiveError = WSAGetLastError();
                if (receiveError == WSAETIMEDOUT)
                    SetError(error, errorSize, "TIMEOUT RECV");
                else
                    FormatError(error, errorSize, "RECV", receiveError);
                return false;
            }

            received += result;

            if ((int)(GetTickCount() - start) > kTotalTimeoutMs)
            {
                SetError(error, errorSize, "TIMEOUT RECV");
                return false;
            }
        }
    }

    void LogFailure(const char* method, const char* path, const char* reason,
                    DWORD elapsed)
    {
        XLOG_WARN("HTTP %s %s failed: %s (%u ms)", method, path, reason,
                  (unsigned int)elapsed);
    }
}

namespace net_http
{
    bool Startup(char* detail, int detailSize)
    {
        if (!g_xnetStarted)
        {
            XNetStartupParams parameters;
            memset(&parameters, 0, sizeof(parameters));
            parameters.cfgSizeOfStruct = sizeof(XNetStartupParams);
            // The sample at HttpSocket.cpp:574 and the header comments say
            // this is silently ignored on retail hardware. The effective
            // value is read back below.
            parameters.cfgFlags = XNET_STARTUP_BYPASS_SECURITY;

            INT result = XNetStartup(&parameters);
            XLOG_INFO("XNetStartup(cfgSize=%u, cfgFlags=0x%02X) returned %d",
                      (unsigned int)parameters.cfgSizeOfStruct,
                      (unsigned int)parameters.cfgFlags,
                      (int)result);
            if (result != 0)
            {
                // Butter and Jelly does this: something else may have brought
                // XNet up first without our flags, which makes LAN packets
                // disappear while every socket call still reports success.
                XLOG_WARN("XNetStartup returned %d; XNetCleanup and retry",
                          (int)result);
                XNetCleanup();
                result = XNetStartup(&parameters);
                XLOG_INFO("XNetStartup retry returned %d", (int)result);
            }
            if (result != 0)
            {
                FormatError(detail, detailSize, "XNETSTARTUP", (int)result);
                return false;
            }
            g_xnetStarted = true;
        }

        if (!g_wsaStarted)
        {
            WSADATA data;
            memset(&data, 0, sizeof(data));
            const int result = WSAStartup(MAKEWORD(2, 2), &data);
            XLOG_INFO("WSAStartup(2.2) returned %d (version %u.%u)",
                      result,
                      (unsigned int)LOBYTE(data.wVersion),
                      (unsigned int)HIBYTE(data.wVersion));
            if (result != 0)
            {
                FormatError(detail, detailSize, "WSASTARTUP", result);
                return false;
            }
            g_wsaStarted = true;
        }

        LogStartupParams();

        if (detail != NULL && detailSize > 0)
            detail[0] = '\0';
        return true;
    }

    bool CheckReady(char* detail, int detailSize)
    {
        const DWORD link = XNetGetEthernetLinkStatus();
        char linkText[96];
        LinkFlagsText(link, linkText, sizeof(linkText));
        if ((link & XNET_ETHERNET_LINK_ACTIVE) == 0)
        {
            XLOG_WARN("Ethernet link status 0x%08X [%s]: cable not active",
                      (unsigned int)link, linkText);
            SetError(detail, detailSize, "NETWORK NOT READY");
            return false;
        }

        XNADDR address;
        memset(&address, 0, sizeof(address));

        DWORD status = XNET_GET_XNADDR_PENDING;
        const DWORD start = GetTickCount();
        while (status == XNET_GET_XNADDR_PENDING)
        {
            status = XNetGetTitleXnAddr(&address);
            if (status != XNET_GET_XNADDR_PENDING)
                break;
            if ((int)(GetTickCount() - start) > kDefaultConnectTimeoutMs)
            {
                XLOG_WARN("XNetGetTitleXnAddr still pending after %u ms",
                          (unsigned int)kDefaultConnectTimeoutMs);
                SetError(detail, detailSize, "NO IP ADDRESS");
                return false;
            }
            Sleep(50);
        }

        unsigned char local[net_address::kIPv4Bytes];
        memcpy(local, &address.ina.s_addr, net_address::kIPv4Bytes);
        char printable[32];
        net_address::FormatIPv4(local, printable, sizeof(printable));
        char statusText[160];
        XnAddrFlagsText(status, statusText, sizeof(statusText));
        char mac[32];
        FormatMac(address.abEnet, mac, sizeof(mac));

        unsigned int tx = 0;
        unsigned int rx = 0;
        LogFrameCounters("at startup", tx, rx);

        // The XNADDR struct exposes only ina, inaOnline, wPortOnline, abEnet
        // and abOnline. There is no SDK API for the subnet mask or gateway
        // address; the flags below say whether a gateway/DNS server exists.
        XLOG_INFO("Network ready: link=0x%08X [%s] xna=0x%08X [%s] "
                  "local=%s mac=%s online=%s",
                  (unsigned int)link, linkText,
                  (unsigned int)status, statusText,
                  printable, mac,
                  (status & XNET_GET_XNADDR_ONLINE) ? "yes" : "no");

        // NONE means XNet is not initialised; ETHERNET means the link exists
        // but no IP address has been assigned yet. A zero address is never
        // usable. Report these as "no IP" instead of letting connect fail with
        // an opaque code.
        if (status == XNET_GET_XNADDR_NONE ||
            status == XNET_GET_XNADDR_ETHERNET ||
            (status & XNET_GET_XNADDR_TROUBLESHOOT) != 0 ||
            address.ina.s_addr == 0)
        {
            XLOG_WARN("Network address unavailable (status=0x%08X [%s], local=%s)",
                      (unsigned int)status, statusText, printable);
            SetError(detail, detailSize, "NO IP ADDRESS");
            return false;
        }

        if (detail != NULL && detailSize > 0)
            detail[0] = '\0';
        return true;
    }

    void Abort()
    {
        CloseActive();
    }

    bool Perform(const http::Request& request, http::Response& response,
                 char* error, int errorSize, int connectTimeoutMs)
    {
        const char* method = request.method[0] != '\0' ? request.method : "GET";
        const char* path = request.path[0] != '\0' ? request.path : "/";
        const int timeout = ClampTimeout(connectTimeoutMs);
        const DWORD totalStart = GetTickCount();

        XLOG_INFO("HTTP %s %s: connect timeout %d ms (requested %d ms)",
                  method, path, timeout, connectTimeoutMs);

        char wire[kMaxRequestWire];
        int wireLength = 0;
        if (!http::SerializeRequest(request, wire, sizeof(wire), wireLength))
        {
            SetError(error, errorSize, "REQUEST TOO LONG");
            LogFailure(method, path, error, GetTickCount() - totalStart);
            return false;
        }

        unsigned char address[net_address::kIPv4Bytes];
        const DWORD resolveStart = GetTickCount();
        if (!Resolve(request.host, address, error, errorSize))
        {
            LogFailure(method, path, error, GetTickCount() - totalStart);
            return false;
        }
        const DWORD resolveMs = GetTickCount() - resolveStart;

        Target target;
        if (!BuildTarget(address, request.port, target, error, errorSize))
        {
            LogFailure(method, path, error, GetTickCount() - totalStart);
            return false;
        }

        SOCKET socketValue = INVALID_SOCKET;
        ConnectReport report;
        memset(&report, 0, sizeof(report));
        report.selectResult = -1;
        report.getpeernameResult = -1;

        const DWORD connectStart = GetTickCount();
        if (!ConnectNonBlocking(target, timeout, report, socketValue))
        {
            // On failure the per-connect helper returns before its own
            // "after connect" counter dump. Log the delta here so a TIMEOUT
            // CONNECT can be attributed to "no packet left" vs "no reply".
            LogFrameCounters("after failed connect", report.txFramesAfter,
                             report.rxFramesAfter);
            XLOG_INFO("connect: frame delta at failure tx=%d rx=%d",
                      (int)(report.txFramesAfter - report.txFramesBefore),
                      (int)(report.rxFramesAfter - report.rxFramesBefore));
            SetError(error, errorSize, report.detail);
            LogFailure(method, path, error, GetTickCount() - totalStart);
            return false;
        }
        const DWORD connectMs = GetTickCount() - connectStart;

        int sent = 0;
        const DWORD sendStart = GetTickCount();
        if (!SendAll(socketValue, wire, wireLength, error, errorSize, sent))
        {
            CloseActive();
            LogFailure(method, path, error, GetTickCount() - totalStart);
            return false;
        }
        const DWORD sendMs = GetTickCount() - sendStart;

        char* raw = (char*)malloc((size_t)kMaxRawResponse);
        if (raw == NULL)
        {
            CloseActive();
            SetError(error, errorSize, "OUT OF MEMORY");
            LogFailure(method, path, error, GetTickCount() - totalStart);
            return false;
        }

        int received = 0;
        const DWORD receiveStart = GetTickCount();
        const bool receivedOk = ReceiveAll(socketValue, raw, kMaxRawResponse,
                                           received, error, errorSize);
        const DWORD receiveMs = GetTickCount() - receiveStart;

        CloseActive();

        if (!receivedOk)
        {
            free(raw);
            LogFailure(method, path, error, GetTickCount() - totalStart);
            return false;
        }

        char parseError[64];
        parseError[0] = '\0';
        if (!http::ParseResponse(raw, received, response,
                                 parseError, sizeof(parseError)))
        {
            free(raw);
            SetError(error, errorSize,
                     parseError[0] != '\0' ? parseError : "BAD RESPONSE");
            LogFailure(method, path, error, GetTickCount() - totalStart);
            return false;
        }

        free(raw);

        const DWORD totalMs = GetTickCount() - totalStart;
        XLOG_INFO("HTTP %s %s -> %s:%d: dns %u ms, connect %u ms, "
                  "tx %d B (%u ms), rx %d B (%u ms), status %d, total %u ms",
                  method, path, request.host, request.port,
                  (unsigned int)resolveMs, (unsigned int)connectMs,
                  sent, (unsigned int)sendMs,
                  received, (unsigned int)receiveMs,
                  response.status, (unsigned int)totalMs);

        return true;
    }

    bool ProbeConnect(const char* host, int port, int timeoutMs, bool blocking,
                      ConnectReport& report)
    {
        const DWORD start = GetTickCount();
        memset(&report, 0, sizeof(report));
        report.blocking = blocking;
        report.selectResult = -1;
        report.getpeernameResult = -1;

        const int timeout = ClampTimeout(timeoutMs);
        XLOG_INFO("probe: %s:%d mode=%s timeout=%d ms (requested %d ms)",
                  host, port, blocking ? "blocking" : "non-blocking",
                  timeout, timeoutMs);

        unsigned char address[net_address::kIPv4Bytes];
        char error[96];
        if (!Resolve(host, address, error, sizeof(error)))
        {
            SetError(report.detail, sizeof(report.detail), error);
            report.elapsedMs = GetTickCount() - start;
            return false;
        }

        Target target;
        if (!BuildTarget(address, port, target, error, sizeof(error)))
        {
            SetError(report.detail, sizeof(report.detail), error);
            report.elapsedMs = GetTickCount() - start;
            return false;
        }

        SetError(report.addressText, sizeof(report.addressText),
                 target.addressText);
        SetError(report.sockaddrText, sizeof(report.sockaddrText),
                 target.sockaddrText);
        memcpy(report.sockaddrBytes, target.bytes, net_address::kSockaddrBytes);

        SOCKET socketValue = INVALID_SOCKET;
        const bool ok = blocking
                            ? ConnectBlocking(target, timeout, report, socketValue)
                            : ConnectNonBlocking(target, timeout, report,
                                                 socketValue);

        // Both connect helpers skip their "after" counter dump on failure.
        // Always read the counters here so the probe can prove whether a SYN
        // actually left the console, for successes and timeouts alike.
        LogFrameCounters("after probe connect", report.txFramesAfter,
                         report.rxFramesAfter);
        XLOG_INFO("probe: frame delta tx=%d rx=%d",
                  (int)(report.txFramesAfter - report.txFramesBefore),
                  (int)(report.rxFramesAfter - report.rxFramesBefore));

        // The probe never uses the connection; close it either way.
        CloseActive();

        if (!ok)
            XLOG_WARN("probe: %s:%d %s FAILED: %s (%u ms)",
                      host, port, blocking ? "blocking" : "non-blocking",
                      report.detail, report.elapsedMs);
        else
            XLOG_INFO("probe: %s:%d %s OK in %u ms",
                      host, port, blocking ? "blocking" : "non-blocking",
                      report.elapsedMs);
        return ok;
    }

    void Shutdown()
    {
        CloseActive();

        unsigned int tx = 0;
        unsigned int rx = 0;
        LogFrameCounters("at shutdown", tx, rx);

        if (g_wsaStarted)
        {
            const int result = WSACleanup();
            XLOG_INFO("WSACleanup returned %d", result);
            g_wsaStarted = false;
        }

        if (g_xnetStarted)
        {
            const INT result = XNetCleanup();
            XLOG_INFO("XNetCleanup returned %d", (int)result);
            g_xnetStarted = false;
        }
    }
}
