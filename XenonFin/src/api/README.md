# API layer (portable)

Jellyfin REST client, JSON parsing, models and HTTP message handling.

Rules:

- No XDK headers, no `<xtl.h>`, no Xbox-specific types.
- No direct sockets, file I/O, or rendering.
- Must compile with a normal C++03 compiler for desktop tests.
- The platform layer supplies HTTP transport, logging, time, and storage
  through small interfaces.

Files:

- `json.h/.cpp` - minimal RFC 8259 parser. Fixed-capacity node pool
  (8192 nodes) and string arena (64 KB), no allocation, no exceptions. Kept
  small and self-written rather than adding a third-party licence/dependency.
- `http_message.h/.cpp` - request serialisation (GET/POST, headers,
  Content-Length, body) and response decoding (status, headers, Content-Length,
  chunked transfer encoding, a 64 KB body cap).
- `config_text.h/.cpp` - tolerant `jellyfin.ini` parser (BOM, CRLF, comments,
  quotes, key aliases, password containing `=`).
- `jellyfin.h/.cpp` - `ParseServerUrl`, request builders for
  `/Users/AuthenticateByName` and `/UserViews`, response parsers, the
  `HttpTransport` seam, and the two-step `Client` used by the worker thread.

Tests: the Phase 2 desktop harness in
`%TEMP%\xenonfin_phase2\test_portable.cpp` covers the parser, HTTP wire format,
ini parser, URL splitting, request headers/body, auth/views responses, the
`Client` flow with a fake transport, and library-screen layout bounds.
