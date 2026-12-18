#pragma once
// Jellyfin server websocket (remote messages from the dashboard).
//
// The server sends dashboard "Send message" to a session only when its
// capabilities list DisplayMessage and it has a websocket open
// (jellyfin SessionManager.SendMessageCommand -> GeneralCommand
// "DisplayMessage" with Arguments Header/Text/TimeoutMs, sent as
// {"MessageType":"GeneralCommand","Data":{...}}; server commit 27d2979).
//
// One worker thread: connect, RFC 6455 handshake on /socket with the
// session's Authorization header, KeepAlive every 25 s (the server drops a
// socket after 60 s without one, SessionWebSocketListener.cs:26), reconnect
// after 10 s on any failure. http:// servers only (no TLS here).
#include <xtl.h>
#include <string>
#include <vector>

namespace xf
{
    class ServerSocket
    {
    public:
        ServerSocket();
        ~ServerSocket();

        // base = "http://host:port[/prefix]", headers = "Authorization: ...\r\n..."
        void Start(const std::string& base, const std::string& headers);
        void Stop();

        // Main thread: what arrived, oldest first. kind "message": dashboard
        // Send message (header, text); kind "playstate": a Playstate command in
        // text (Stop, Pause, Unpause, PlayPause, NextTrack, PreviousTrack, ...).
        struct Message { std::string kind, header, text; };
        bool Pop(Message& out);

    private:
        static DWORD WINAPI ThreadMain(LPVOID self);
        void Run();
        bool Session();                       // one connection; false on failure
        bool SendFrame(int opcode, const char* data, int len);
        void OnText(const std::string& text);

        HANDLE m_thread;
        volatile LONG m_stop;
        unsigned int m_socket;
        std::string m_base, m_headers, m_host, m_path;
        int m_port;
        CRITICAL_SECTION m_lock;
        std::vector<Message> m_queue;

        ServerSocket(const ServerSocket&);
        ServerSocket& operator=(const ServerSocket&);
    };
}
