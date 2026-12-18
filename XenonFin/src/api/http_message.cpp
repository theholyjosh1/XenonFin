// http_message.cpp - portable HTTP request/response handling.

#include "http_message.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace
{
    char Lower(char c)
    {
        if (c >= 'A' && c <= 'Z')
            return (char)(c - 'A' + 'a');
        return c;
    }

    void CopyText(char* dest, int destSize, const char* source)
    {
        if (dest == 0 || destSize <= 0)
            return;

        if (source == 0)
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

    bool Fail(char* error, int errorSize, const char* reason)
    {
        CopyText(error, errorSize, reason);
        return false;
    }

    bool NameIs(const char* name, int nameLength, const char* expected)
    {
        const int expectedLength = (int)strlen(expected);
        if (nameLength != expectedLength)
            return false;

        for (int i = 0; i < nameLength; ++i)
        {
            if (Lower(name[i]) != expected[i])
                return false;
        }
        return true;
    }

    bool ContainsIgnoreCase(const char* text, int textLength, const char* needle)
    {
        const int needleLength = (int)strlen(needle);
        if (needleLength == 0 || textLength < needleLength)
            return false;

        for (int i = 0; i + needleLength <= textLength; ++i)
        {
            int j = 0;
            while (j < needleLength && Lower(text[i + j]) == needle[j])
                ++j;
            if (j == needleLength)
                return true;
        }
        return false;
    }

    int HexDigit(char c)
    {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    // Copies the body, honouring the cap, and reports whether it was cut.
    void CopyBody(const char* source, int length, http::Response& out, bool& cut)
    {
        cut = false;
        if (length < 0)
            length = 0;

        int copy = length;
        if (copy > http::kMaxBody)
        {
            copy = http::kMaxBody;
            cut = true;
        }

        if (copy > 0)
            memcpy(out.body, source, (size_t)copy);
        out.body[copy] = '\0';
        out.bodyLength = copy;

        if (cut)
            out.truncated = true;
    }

    // Decodes "Transfer-Encoding: chunked". Stops at the terminating chunk or
    // when the cap is reached; a short input sets truncated.
    void DecodeChunked(const char* body, int bodyLength, http::Response& out)
    {
        int pos = 0;
        int written = 0;

        while (pos < bodyLength)
        {
            // chunk size line
            int lineEnd = pos;
            while (lineEnd < bodyLength && body[lineEnd] != '\r' &&
                   body[lineEnd] != '\n')
                ++lineEnd;

            if (lineEnd >= bodyLength)
            {
                out.truncated = true;
                break;
            }

            int size = 0;
            int digits = 0;
            int i = pos;
            while (i < lineEnd)
            {
                const int digit = HexDigit(body[i]);
                if (digit < 0)
                    break;
                size = size * 16 + digit;
                ++digits;
                ++i;
                if (digits > 8)
                    break;
            }

            if (digits == 0)
            {
                // Not a chunk header; treat the rest as opaque data.
                out.truncated = true;
                break;
            }

            // Skip the CRLF after the size line.
            int dataStart = lineEnd;
            while (dataStart < bodyLength &&
                   (body[dataStart] == '\r' || body[dataStart] == '\n'))
                ++dataStart;

            if (size == 0)
                break; // last chunk; trailers are ignored

            if (size > bodyLength - dataStart)
            {
                // Incomplete chunk: keep what arrived.
                const int available = bodyLength - dataStart;
                if (written + available > http::kMaxBody)
                {
                    out.truncated = true;
                    break;
                }
                memcpy(out.body + written, body + dataStart, (size_t)available);
                written += available;
                out.truncated = true;
                break;
            }

            if (written + size > http::kMaxBody)
            {
                const int room = http::kMaxBody - written;
                memcpy(out.body + written, body + dataStart, (size_t)room);
                written += room;
                out.truncated = true;
                break;
            }

            memcpy(out.body + written, body + dataStart, (size_t)size);
            written += size;
            pos = dataStart + size;

            // Skip the CRLF after the chunk data.
            while (pos < bodyLength && (body[pos] == '\r' || body[pos] == '\n'))
                ++pos;
        }

        out.body[written] = '\0';
        out.bodyLength = written;
    }
}

namespace http
{
    void SetHeader(Request& request, const char* name, const char* value)
    {
        if (name == 0 || value == 0)
            return;

        if (request.headerCount >= kMaxHeaders)
            return;

        Header& header = request.headers[request.headerCount++];
        CopyText(header.name, sizeof(header.name), name);
        CopyText(header.value, sizeof(header.value), value);
    }

    bool SetBody(Request& request, const char* text, int length)
    {
        request.body = 0;
        request.bodyLength = 0;

        if (text == 0 || length <= 0)
            return true;

        if (length >= (int)sizeof(request.bodyBuffer))
            return false;

        memcpy(request.bodyBuffer, text, (size_t)length);
        request.bodyBuffer[length] = '\0';
        request.body = request.bodyBuffer;
        request.bodyLength = length;
        return true;
    }

    bool SerializeRequest(const Request& request, char* out, int outSize,
                          int& outLength)
    {
        outLength = 0;

        if (out == 0 || outSize <= 0)
            return false;

        const char* method = request.method[0] != '\0' ? request.method : "GET";
        const char* path = request.path[0] != '\0' ? request.path : "/";

        int written = _snprintf(out, (size_t)outSize,
                                "%s %s HTTP/1.1\r\n", method, path);
        if (written < 0 || written >= outSize)
            return false;

        if (request.port > 0 && request.port != 80)
            written += _snprintf(out + written, (size_t)(outSize - written),
                                 "Host: %s:%d\r\n", request.host, request.port);
        else
            written += _snprintf(out + written, (size_t)(outSize - written),
                                 "Host: %s\r\n", request.host);

        if (written < 0 || written >= outSize)
            return false;

        written += _snprintf(out + written, (size_t)(outSize - written),
                             "Connection: close\r\n");
        if (written < 0 || written >= outSize)
            return false;

        for (int i = 0; i < request.headerCount; ++i)
        {
            written += _snprintf(out + written, (size_t)(outSize - written),
                                 "%s: %s\r\n",
                                 request.headers[i].name,
                                 request.headers[i].value);
            if (written < 0 || written >= outSize)
                return false;
        }

        if (request.body != 0 && request.bodyLength > 0)
        {
            written += _snprintf(out + written, (size_t)(outSize - written),
                                 "Content-Length: %d\r\n", request.bodyLength);
            if (written < 0 || written >= outSize)
                return false;
        }

        written += _snprintf(out + written, (size_t)(outSize - written), "\r\n");
        if (written < 0 || written >= outSize)
            return false;

        if (request.body != 0 && request.bodyLength > 0)
        {
            if (written + request.bodyLength >= outSize)
                return false;
            memcpy(out + written, request.body, (size_t)request.bodyLength);
            written += request.bodyLength;
        }

        outLength = written;
        return true;
    }

    bool ParseResponse(const char* raw, int rawLength, Response& out,
                       char* error, int errorSize)
    {
        out.status = 0;
        out.contentType[0] = '\0';
        out.contentLength = -1;
        out.chunked = false;
        out.truncated = false;
        out.body[0] = '\0';
        out.bodyLength = 0;
        out.bytesSeen = rawLength;

        if (raw == 0 || rawLength <= 0)
            return Fail(error, errorSize, "EMPTY RESPONSE");

        // Status line: "HTTP/1.1 200 OK".
        if (rawLength < 12 || strncmp(raw, "HTTP/", 5) != 0)
            return Fail(error, errorSize, "BAD STATUS LINE");

        int lineEnd = 0;
        while (lineEnd < rawLength && raw[lineEnd] != '\r' && raw[lineEnd] != '\n')
            ++lineEnd;

        int statusStart = 5;
        while (statusStart < lineEnd && raw[statusStart] != ' ')
            ++statusStart;
        while (statusStart < lineEnd && raw[statusStart] == ' ')
            ++statusStart;

        if (statusStart + 3 > lineEnd)
            return Fail(error, errorSize, "BAD STATUS LINE");

        char statusText[4];
        statusText[0] = raw[statusStart];
        statusText[1] = raw[statusStart + 1];
        statusText[2] = raw[statusStart + 2];
        statusText[3] = '\0';

        for (int i = 0; i < 3; ++i)
        {
            if (statusText[i] < '0' || statusText[i] > '9')
                return Fail(error, errorSize, "BAD STATUS CODE");
        }

        out.status = atoi(statusText);

        // Consume the status-line terminator (one CRLF or LF).
        int headerStart = lineEnd;
        if (headerStart < rawLength && raw[headerStart] == '\r')
            ++headerStart;
        if (headerStart < rawLength && raw[headerStart] == '\n')
            ++headerStart;

        int bodyStart = rawLength;
        int scan = headerStart;

        // Header block ends at the first empty line. Consume exactly one line
        // terminator per header line: skipping all CR/LF here would swallow the
        // blank separator and treat the body as headers.
        while (scan < rawLength)
        {
            int end = scan;
            while (end < rawLength && raw[end] != '\r' && raw[end] != '\n')
                ++end;

            if (end == scan)
            {
                bodyStart = end;
                while (bodyStart < rawLength &&
                       (raw[bodyStart] == '\r' || raw[bodyStart] == '\n'))
                    ++bodyStart;
                break;
            }

            // name: value
            int colon = scan;
            while (colon < end && raw[colon] != ':')
                ++colon;

            if (colon < end)
            {
                const char* name = raw + scan;
                const int nameLength = colon - scan;

                int valueStart = colon + 1;
                while (valueStart < end &&
                       (raw[valueStart] == ' ' || raw[valueStart] == '\t'))
                    ++valueStart;

                const char* value = raw + valueStart;
                const int valueLength = end - valueStart;

                if (NameIs(name, nameLength, "content-type"))
                {
                    int copy = valueLength;
                    if (copy > (int)sizeof(out.contentType) - 1)
                        copy = (int)sizeof(out.contentType) - 1;
                    memcpy(out.contentType, value, (size_t)copy);
                    out.contentType[copy] = '\0';
                }
                else if (NameIs(name, nameLength, "content-length"))
                {
                    char number[24];
                    int copy = valueLength;
                    if (copy > (int)sizeof(number) - 1)
                        copy = (int)sizeof(number) - 1;
                    memcpy(number, value, (size_t)copy);
                    number[copy] = '\0';
                    out.contentLength = atoi(number);
                }
                else if (NameIs(name, nameLength, "transfer-encoding"))
                {
                    if (ContainsIgnoreCase(value, valueLength, "chunked"))
                        out.chunked = true;
                }
            }

            scan = end;
            if (scan < rawLength && raw[scan] == '\r')
                ++scan;
            if (scan < rawLength && raw[scan] == '\n')
                ++scan;
        }

        if (bodyStart >= rawLength)
        {
            // No body at all.
            out.body[0] = '\0';
            out.bodyLength = 0;
            return true;
        }

        const int bodyLength = rawLength - bodyStart;

        if (out.chunked)
        {
            DecodeChunked(raw + bodyStart, bodyLength, out);
            return true;
        }

        bool cut = false;
        CopyBody(raw + bodyStart, bodyLength, out, cut);

        if (out.contentLength >= 0 && out.bodyLength < out.contentLength)
            out.truncated = true;

        return true;
    }
}
