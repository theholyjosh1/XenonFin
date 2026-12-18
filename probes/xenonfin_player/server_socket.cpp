#include "server_socket.h"
#include <winsockx.h>
#include <stdio.h>
#include <stdlib.h>
#include "Json.h"
#include "Log.h"

namespace xf
{
    namespace
    {
        const DWORD kKeepAliveMs = 25000;
        const DWORD kRetryMs = 10000;

        std::string Base64(const unsigned char* p, int n)
        {
            static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string s;
            for (int i = 0; i < n; i += 3)
            {
                const unsigned v = (p[i] << 16) | ((i + 1 < n ? p[i + 1] : 0) << 8) | (i + 2 < n ? p[i + 2] : 0);
                s += k[(v >> 18) & 63];
                s += k[(v >> 12) & 63];
                s += i + 1 < n ? k[(v >> 6) & 63] : '=';
                s += i + 2 < n ? k[v & 63] : '=';
            }
            return s;
        }

        // Waits up to ms for data; 1 ready, 0 timeout, -1 error.
        int WaitReadable(SOCKET s, DWORD ms)
        {
            fd_set r;
            FD_ZERO(&r);
            FD_SET(s, &r);
            timeval tv = { (long)(ms / 1000), (long)((ms % 1000) * 1000) };
            const int n = select(0, &r, NULL, NULL, &tv);
            return n < 0 ? -1 : (n > 0 ? 1 : 0);
        }

        // Exactly n bytes, giving up after 10 s or on stop.
        bool RecvAll(SOCKET s, char* p, int n, volatile LONG* stop)
        {
            DWORD start = GetTickCount();
            while (n > 0)
            {
                if (*stop || GetTickCount() - start > 10000) return false;
                const int w = WaitReadable(s, 500);
                if (w < 0) return false;
                if (w == 0) continue;
                const int got = recv(s, p, n, 0);
                if (got <= 0) return false;
                p += got;
                n -= got;
            }
            return true;
        }
    }

    ServerSocket::ServerSocket() : m_thread(NULL), m_stop(0), m_socket((unsigned int)INVALID_SOCKET), m_port(80)
    {
        InitializeCriticalSection(&m_lock);
    }

    ServerSocket::~ServerSocket()
    {
        Stop();
        DeleteCriticalSection(&m_lock);
    }

    void ServerSocket::Start(const std::string& base, const std::string& headers)
    {
        Stop();
        m_base = base;
        m_headers = headers;
        // http://host[:port][/prefix]
        m_host.clear();
        m_path = "/socket";
        m_port = 80;
        if (base.compare(0, 7, "http://") != 0)
        {
            Log::Write("WS off: only http:// servers (%s)", base.compare(0, 8, "https://") == 0 ? "https" : "bad url");
            return;
        }
        std::string rest = base.substr(7);
        const size_t slash = rest.find('/');
        if (slash != std::string::npos) { m_path = rest.substr(slash) + "/socket"; rest = rest.substr(0, slash); }
        const size_t colon = rest.find(':');
        if (colon != std::string::npos) { m_port = atoi(rest.c_str() + colon + 1); rest = rest.substr(0, colon); }
        m_host = rest;
        m_stop = 0;
        m_thread = CreateThread(NULL, 64 * 1024, ThreadMain, this, 0, NULL);
        Log::Write("WS start %s:%d%s thread=%p", m_host.c_str(), m_port, m_path.c_str(), m_thread);
    }

    void ServerSocket::Stop()
    {
        if (!m_thread) return;
        InterlockedExchange(&m_stop, 1);
        WaitForSingleObject(m_thread, 5000);
        CloseHandle(m_thread);
        m_thread = NULL;
        Log::Write("WS stopped");
    }

    bool ServerSocket::Pop(Message& out)
    {
        EnterCriticalSection(&m_lock);
        const bool any = !m_queue.empty();
        if (any)
        {
            out = m_queue.front();
            m_queue.erase(m_queue.begin());
        }
        LeaveCriticalSection(&m_lock);
        return any;
    }

    DWORD WINAPI ServerSocket::ThreadMain(LPVOID self)
    {
        ((ServerSocket*)self)->Run();
        return 0;
    }

    void ServerSocket::Run()
    {
        int failures = 0;
        while (!m_stop)
        {
            if (Session()) failures = 0;
            else ++failures;
            // Retry after 10 s (the log line only for the first few failures).
            for (DWORD waited = 0; waited < kRetryMs && !m_stop; waited += 250) Sleep(250);
            if (failures == 3) Log::Write("WS still failing; retrying every %lu s quietly", kRetryMs / 1000);
        }
    }

    bool ServerSocket::Session()
    {
        const unsigned long ip = inet_addr(m_host.c_str());
        if (ip == INADDR_NONE)
        {
            Log::Write("WS off: needs an IP address, not '%s'", m_host.c_str());
            InterlockedExchange(&m_stop, 1);
            return false;
        }
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return false;
        BOOL yes = TRUE;
        setsockopt(s, SOL_SOCKET, 0x5801, (const char*)&yes, sizeof(yes));   // SO_XBOX_INSECURE, as Http.cpp
        sockaddr_in sa;
        ZeroMemory(&sa, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons((u_short)m_port);
        sa.sin_addr.s_addr = ip;
        if (connect(s, (sockaddr*)&sa, sizeof(sa)) != 0)
        {
            Log::Write("WS connect failed error=%d", WSAGetLastError());
            closesocket(s);
            return false;
        }
        m_socket = (unsigned int)s;

        // RFC 6455 4.1 opening handshake. The accept hash is not checked
        // (no SHA-1 here); the 101 status is.
        unsigned char key[16];
        for (int i = 0; i < 16; ++i) key[i] = (unsigned char)(rand() ^ (GetTickCount() >> (i % 8)));
        char portText[16];
        sprintf_s(portText, "%d", m_port);
        const std::string req = "GET " + m_path + " HTTP/1.1\r\nHost: " + m_host + ":" + portText +
                                "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " +
                                Base64(key, 16) + "\r\nSec-WebSocket-Version: 13\r\n" + m_headers + "\r\n";
        bool ok = send(s, req.c_str(), (int)req.size(), 0) == (int)req.size();
        std::string head;
        while (ok && head.find("\r\n\r\n") == std::string::npos && head.size() < 4096)
        {
            char c;
            ok = RecvAll(s, &c, 1, &m_stop);
            if (ok) head += c;
        }
        const bool upgraded = ok && head.compare(0, 12, "HTTP/1.1 101") == 0;
        Log::Write("WS handshake %s", upgraded ? "ok (101)" : (head.empty() ? "no reply" : head.substr(0, head.find('\r')).c_str()));
        if (!upgraded)
        {
            closesocket(s);
            m_socket = (unsigned int)INVALID_SOCKET;
            return false;
        }

        static const char kKeep[] = "{\"MessageType\":\"KeepAlive\"}";
        SendFrame(1, kKeep, (int)strlen(kKeep));
        DWORD lastKeep = GetTickCount();
        std::string message;      // text frames joined until FIN
        int received = 0;
        while (!m_stop)
        {
            if (GetTickCount() - lastKeep >= kKeepAliveMs)
            {
                if (!SendFrame(1, kKeep, (int)strlen(kKeep))) break;
                lastKeep = GetTickCount();
            }
            const int w = WaitReadable(s, 500);
            if (w < 0) break;
            if (w == 0) continue;
            unsigned char h[2];
            if (!RecvAll(s, (char*)h, 2, &m_stop)) break;
            const bool fin = (h[0] & 0x80) != 0;
            const int opcode = h[0] & 0x0F;
            unsigned long long len = h[1] & 0x7F;
            // Lengths are big-endian on the wire (RFC 6455 5.2), read byte by byte.
            if (len == 126)
            {
                unsigned char e[2];
                if (!RecvAll(s, (char*)e, 2, &m_stop)) break;
                len = (e[0] << 8) | e[1];
            }
            else if (len == 127)
            {
                unsigned char e[8];
                if (!RecvAll(s, (char*)e, 8, &m_stop)) break;
                len = 0;
                for (int i = 0; i < 8; ++i) len = (len << 8) | e[i];
            }
            unsigned char mask[4] = { 0, 0, 0, 0 };
            const bool masked = (h[1] & 0x80) != 0;
            if (masked && !RecvAll(s, (char*)mask, 4, &m_stop)) break;
            if (len > 256 * 1024) { Log::Write("WS frame too large (%lu bytes)", (unsigned long)len); break; }
            std::string payload((size_t)len, '\0');
            if (len && !RecvAll(s, &payload[0], (int)len, &m_stop)) break;
            if (masked) for (size_t i = 0; i < payload.size(); ++i) payload[i] ^= mask[i & 3];
            if (opcode == 8) { Log::Write("WS closed by server"); break; }
            if (opcode == 9) { SendFrame(10, payload.data(), (int)payload.size()); continue; }
            if (opcode == 10) continue;
            if (opcode == 1 || opcode == 0)
            {
                message += payload;
                if (!fin) continue;
                if (++received == 1) Log::Write("WS first message %u bytes", (unsigned)message.size());
                OnText(message);
                message.clear();
            }
        }
        closesocket(s);
        m_socket = (unsigned int)INVALID_SOCKET;
        Log::Write("WS disconnected after %d messages", received);
        return received > 0;
    }

    // Client frames are always masked (RFC 6455 5.3).
    bool ServerSocket::SendFrame(int opcode, const char* data, int len)
    {
        std::string f;
        f += (char)(0x80 | opcode);
        if (len < 126) f += (char)(0x80 | len);
        else
        {
            f += (char)(0x80 | 126);
            f += (char)((len >> 8) & 0xFF);
            f += (char)(len & 0xFF);
        }
        unsigned char mask[4];
        for (int i = 0; i < 4; ++i) mask[i] = (unsigned char)rand();
        f.append((const char*)mask, 4);
        for (int i = 0; i < len; ++i) f += (char)(data[i] ^ mask[i & 3]);
        return send((SOCKET)m_socket, f.data(), (int)f.size(), 0) == (int)f.size();
    }

    void ServerSocket::OnText(const std::string& text)
    {
        Json::Value j;
        std::string err;
        if (!Json::Parse(text, j, err) || !j.IsObject()) return;
        const std::string type = j["MessageType"].Str();
        if (type == "ForceKeepAlive" || type == "KeepAlive") return;
        const Json::Value& d = j["Data"];
        const std::string name = d["Name"].Str();
        Log::Write("WS message %s%s%s", type.c_str(), name.empty() ? "" : " ", name.c_str());
        Message m;
        if (type == "Playstate")
        {
            // PlaystateRequest {Command, SeekPositionTicks, ControllingUserId}
            // (MediaBrowser.Model/Session/PlaystateRequest.cs; enum as a string).
            m.kind = "playstate";
            m.text = d["Command"].Str();
            Log::Write("WS Playstate %s", m.text.c_str());
            EnterCriticalSection(&m_lock);
            if (m_queue.size() < 8) m_queue.push_back(m);
            LeaveCriticalSection(&m_lock);
            return;
        }
        if (type != "GeneralCommand" || name != "DisplayMessage") return;
        m.kind = "message";
        m.header = d["Arguments"]["Header"].Str();
        m.text = d["Arguments"]["Text"].Str();
        EnterCriticalSection(&m_lock);
        if (m_queue.size() < 8) m_queue.push_back(m);
        LeaveCriticalSection(&m_lock);
    }
}
