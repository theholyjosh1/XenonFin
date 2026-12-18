// http_message.h - portable HTTP request/response handling.
//
// The platform layer only moves bytes: this file serialises the request that
// goes out and decodes the raw response that comes back (status line, headers,
// Content-Length, chunked transfer encoding, size cap). Keeping it portable
// means the wire format can be unit-tested on the desktop.

#ifndef XENONFIN_API_HTTP_MESSAGE_H
#define XENONFIN_API_HTTP_MESSAGE_H

namespace http
{
    const int kMaxHeaders     = 8;
    const int kMaxBody        = 65536;   // response body cap (bytes)
    const int kMaxHeaderValue = 512;
    const int kMaxRequestBytes = 4096;   // serialized request cap

    struct Header
    {
        char name[40];
        char value[kMaxHeaderValue];
    };

    struct Request
    {
        char    method[8];      // "GET" or "POST"
        char    host[80];       // host name or dotted IP, no scheme
        int     port;           // 80 when the URL did not specify one
        char    path[256];      // starts with '/', includes the query string
        Header  headers[kMaxHeaders];
        int     headerCount;
        char    bodyBuffer[1536]; // owned storage for small JSON bodies
        const char* body;         // points at bodyBuffer (or 0)
        int     bodyLength;
    };

    struct Response
    {
        int  status;            // 0 if no valid status line
        char contentType[64];
        int  contentLength;     // -1 when absent
        bool chunked;
        bool truncated;         // body hit kMaxBody or was cut short
        char body[kMaxBody + 1];
        int  bodyLength;
        int  bytesSeen;         // raw bytes the platform received
    };

    // Adds a header; ignores duplicates and overflow.
    void SetHeader(Request& request, const char* name, const char* value);

    // Copies a request body into the request's own buffer. Returns false when
    // the body does not fit.
    bool SetBody(Request& request, const char* text, int length);

    // Writes the full request (request line, Host, Connection: close, headers,
    // Content-Length when a body is present, blank line, body).
    bool SerializeRequest(const Request& request, char* out, int outSize,
                          int& outLength);

    // Decodes a complete raw response. Returns false only when the status line
    // or headers are malformed; a truncated body sets out.truncated.
    bool ParseResponse(const char* raw, int rawLength, Response& out,
                       char* error, int errorSize);
}

#endif // XENONFIN_API_HTTP_MESSAGE_H
