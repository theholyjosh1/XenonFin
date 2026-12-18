// jellyfin.cpp - portable Jellyfin request builders, response parsers and client.

#include "jellyfin.h"
#include "json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace
{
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

    void SetError(char* error, int errorSize, const char* text)
    {
        CopyText(error, errorSize, text);
    }

    char Lower(char c)
    {
        if (c >= 'A' && c <= 'Z')
            return (char)(c - 'A' + 'a');
        return c;
    }

    bool StartsWithIgnoreCase(const char* text, const char* prefix)
    {
        int i = 0;
        while (prefix[i] != '\0')
        {
            if (text[i] == '\0' || Lower(text[i]) != Lower(prefix[i]))
                return false;
            ++i;
        }
        return true;
    }

    bool IsDigit(char c)
    {
        return c >= '0' && c <= '9';
    }

    // Appends one JSON string character, escaping what RFC 8259 requires.
    bool AppendEscapedJson(char* out, int outSize, int& length, const char* text)
    {
        for (int i = 0; text[i] != '\0'; ++i)
        {
            const unsigned char c = (unsigned char)text[i];
            const char* escape = 0;
            char unicode[7];

            switch (c)
            {
            case '"':  escape = "\\\""; break;
            case '\\': escape = "\\\\"; break;
            case '\b': escape = "\\b";  break;
            case '\f': escape = "\\f";  break;
            case '\n': escape = "\\n";  break;
            case '\r': escape = "\\r";  break;
            case '\t': escape = "\\t";  break;
            default:
                if (c < 0x20)
                {
                    _snprintf(unicode, sizeof(unicode), "\\u%04X", (unsigned int)c);
                    escape = unicode;
                }
                break;
            }

            if (escape != 0)
            {
                for (int j = 0; escape[j] != '\0'; ++j)
                {
                    if (length >= outSize - 1)
                        return false;
                    out[length++] = escape[j];
                }
            }
            else
            {
                if (length >= outSize - 1)
                    return false;
                out[length++] = (char)c;
            }
        }

        out[length] = '\0';
        return true;
    }

    bool AppendText(char* out, int outSize, int& length, const char* text)
    {
        for (int i = 0; text[i] != '\0'; ++i)
        {
            if (length >= outSize - 1)
                return false;
            out[length++] = text[i];
        }
        out[length] = '\0';
        return true;
    }

    bool AppendInt(char* out, int outSize, int& length, int value)
    {
        char number[16];
        _snprintf(number, sizeof(number) - 1, "%d", value);
        number[sizeof(number) - 1] = '\0';
        return AppendText(out, outSize, length, number);
    }

    // Frees a heap JSON document on every return path. The parser needs about
    // 460 KB with the current limits, far too much for the worker stack.
    struct DocumentMemory
    {
        json::Document* document;

        DocumentMemory()
            : document((json::Document*)malloc(sizeof(json::Document)))
        {
        }

        ~DocumentMemory()
        {
            if (document != 0)
                free(document);
        }
    };
}

namespace jellyfin
{
    const char* ClientName()
    {
        return "XenonFin";
    }

    const char* DeviceName()
    {
        return "Xbox 360";
    }

    const char* DeviceId()
    {
        // Stable per application; Jellyfin uses it to remember the session.
        return "xenonfin-360";
    }

    const char* ClientVersion()
    {
        return "1.0.0";
    }

    const char* ErrorText(int error)
    {
        switch (error)
        {
        case ErrorNone:             return "OK";
        case ErrorConfigMissing:    return "JELLYFIN.INI MISSING";
        case ErrorConfigInvalid:    return "BAD JELLYFIN.INI";
        case ErrorBadUrl:           return "BAD SERVER URL";
        case ErrorHttpsUnsupported: return "HTTPS NOT SUPPORTED";
        case ErrorNetworkNotReady:  return "NETWORK NOT READY";
        case ErrorConnect:          return "CONNECT FAILED";
        case ErrorTimeout:          return "TIMEOUT";
        case ErrorHttpStatus:       return "HTTP ERROR";
        case ErrorBadCredentials:   return "BAD USERNAME OR PASSWORD";
        case ErrorParse:            return "BAD SERVER RESPONSE";
        case ErrorTooLarge:         return "RESPONSE TOO LARGE";
        case ErrorNoToken:          return "NO TOKEN IN RESPONSE";
        case ErrorRequestTooLong:   return "REQUEST TOO LONG";
        default:                    return "UNKNOWN ERROR";
        }
    }

    bool ParseServerUrl(const char* url, Config& config,
                        char* error, int errorSize)
    {
        if (url == 0 || url[0] == '\0')
        {
            SetError(error, errorSize, "EMPTY SERVER URL");
            return false;
        }

        if (StartsWithIgnoreCase(url, "https://"))
        {
            SetError(error, errorSize, "HTTPS IS NOT SUPPORTED");
            return false;
        }

        if (!StartsWithIgnoreCase(url, "http://"))
        {
            SetError(error, errorSize, "URL MUST START WITH http://");
            return false;
        }

        const char* p = url + 7;
        const char* authorityEnd = p;
        while (*authorityEnd != '\0' && *authorityEnd != '/')
            ++authorityEnd;

        if (authorityEnd == p)
        {
            SetError(error, errorSize, "MISSING HOST");
            return false;
        }

        // Split host[:port]. IPv6 literals are not supported.
        const char* hostBegin = p;
        const char* hostEnd = authorityEnd;
        const char* colon = 0;
        for (const char* q = p; q < authorityEnd; ++q)
        {
            if (*q == ':')
                colon = q;
            if (*q == '[' || *q == ']' || *q == ' ' || *q == '\t' ||
                *q == '@' || *q == '?' || *q == '#' || *q < 0x20)
            {
                SetError(error, errorSize, "BAD HOST");
                return false;
            }
        }

        int port = 80;
        if (colon != 0)
        {
            hostEnd = colon;
            ++colon;

            if (colon == authorityEnd)
            {
                SetError(error, errorSize, "MISSING PORT");
                return false;
            }

            int value = 0;
            for (const char* q = colon; q < authorityEnd; ++q)
            {
                if (!IsDigit(*q))
                {
                    SetError(error, errorSize, "BAD PORT");
                    return false;
                }
                value = value * 10 + (*q - '0');
                if (value > 65535)
                {
                    SetError(error, errorSize, "BAD PORT");
                    return false;
                }
            }

            if (value == 0)
            {
                SetError(error, errorSize, "BAD PORT");
                return false;
            }
            port = value;
        }

        const int hostLength = (int)(hostEnd - hostBegin);
        if (hostLength <= 0 || hostLength >= (int)sizeof(config.host))
        {
            SetError(error, errorSize, "BAD HOST");
            return false;
        }

        // Optional path prefix (Jellyfin behind a reverse proxy).
        char basePath[sizeof(config.basePath)];
        basePath[0] = '\0';
        int baseLength = 0;
        for (const char* q = authorityEnd; *q != '\0'; ++q)
        {
            if (*q == '?' || *q == '#' || *q == ' ' || *q < 0x20)
            {
                SetError(error, errorSize, "BAD URL PATH");
                return false;
            }
            if (baseLength >= (int)sizeof(basePath) - 1)
            {
                SetError(error, errorSize, "URL PATH TOO LONG");
                return false;
            }
            basePath[baseLength++] = *q;
        }
        basePath[baseLength] = '\0';

        // Drop a trailing slash so paths join with a single '/'.
        while (baseLength > 0 && basePath[baseLength - 1] == '/')
            basePath[--baseLength] = '\0';

        CopyText(config.server, sizeof(config.server), url);
        for (int i = 0; i < hostLength; ++i)
            config.host[i] = hostBegin[i];
        config.host[hostLength] = '\0';
        config.port = port;
        CopyText(config.basePath, sizeof(config.basePath), basePath);

        if (error != 0 && errorSize > 0)
            error[0] = '\0';
        return true;
    }

    bool BuildAuthRequest(const Config& config, http::Request& out,
                          char* error, int errorSize)
    {
        memset(&out, 0, sizeof(out));

        CopyText(out.method, sizeof(out.method), "POST");
        CopyText(out.host, sizeof(out.host), config.host);
        out.port = config.port;

        char path[sizeof(out.path)];
        int length = 0;
        path[0] = '\0';
        if (!AppendText(path, sizeof(path), length, config.basePath) ||
            !AppendText(path, sizeof(path), length, "/Users/AuthenticateByName"))
        {
            SetError(error, errorSize, "AUTH PATH TOO LONG");
            return false;
        }
        CopyText(out.path, sizeof(out.path), path);

        char auth[256];
        _snprintf(auth, sizeof(auth) - 1,
                  "MediaBrowser Client=\"%s\", Device=\"%s\", DeviceId=\"%s\", Version=\"%s\"",
                  ClientName(), DeviceName(), DeviceId(), ClientVersion());
        auth[sizeof(auth) - 1] = '\0';

        http::SetHeader(out, "Accept", "application/json");
        http::SetHeader(out, "Content-Type", "application/json");
        http::SetHeader(out, "Authorization", auth);
        http::SetHeader(out, "X-Emby-Authorization", auth);

        char body[1400];
        int bodyLength = 0;
        body[0] = '\0';
        if (!AppendText(body, sizeof(body), bodyLength, "{\"Username\":\"") ||
            !AppendEscapedJson(body, sizeof(body), bodyLength, config.username) ||
            !AppendText(body, sizeof(body), bodyLength, "\",\"Pw\":\"") ||
            !AppendEscapedJson(body, sizeof(body), bodyLength, config.password) ||
            !AppendText(body, sizeof(body), bodyLength, "\"}"))
        {
            SetError(error, errorSize, "AUTH BODY TOO LONG");
            return false;
        }

        if (!http::SetBody(out, body, bodyLength))
        {
            SetError(error, errorSize, "AUTH BODY TOO LONG");
            return false;
        }

        if (error != 0 && errorSize > 0)
            error[0] = '\0';
        return true;
    }

    bool ParseAuthResponse(const http::Response& response, Session& out,
                           char* error, int errorSize)
    {
        memset(&out, 0, sizeof(out));

        if (response.status == 401 || response.status == 403)
        {
            SetError(error, errorSize, "BAD USERNAME OR PASSWORD");
            return false;
        }

        if (response.status != 200)
        {
            char detail[48];
            _snprintf(detail, sizeof(detail) - 1, "HTTP %d", response.status);
            detail[sizeof(detail) - 1] = '\0';
            SetError(error, errorSize, detail);
            return false;
        }

        DocumentMemory memory;
        if (memory.document == 0)
        {
            SetError(error, errorSize, "OUT OF MEMORY");
            return false;
        }

        if (!json::Parse(response.body, response.bodyLength, *memory.document))
        {
            char detail[96];
            _snprintf(detail, sizeof(detail) - 1, "PARSE: %s",
                      memory.document->error);
            detail[sizeof(detail) - 1] = '\0';
            SetError(error, errorSize, detail);
            return false;
        }

        const json::Document& document = *memory.document;
        const json::Value* root = json::Root(document);
        const json::Value* token = json::Member(document, root, "AccessToken");
        if (!json::IsType(token, json::TypeString) || json::String(document, token)[0] == '\0')
        {
            SetError(error, errorSize, "NO ACCESS TOKEN");
            return false;
        }

        CopyText(out.accessToken, sizeof(out.accessToken), json::String(document, token));

        const json::Value* user = json::Member(document, root, "User");
        const json::Value* userId = json::Member(document, user, "Id");
        if (!json::IsType(userId, json::TypeString) || json::String(document, userId)[0] == '\0')
        {
            SetError(error, errorSize, "NO USER ID");
            return false;
        }

        CopyText(out.userId, sizeof(out.userId), json::String(document, userId));

        const json::Value* userName = json::Member(document, user, "Name");
        if (json::IsType(userName, json::TypeString))
            CopyText(out.userName, sizeof(out.userName), json::String(document, userName));

        if (error != 0 && errorSize > 0)
            error[0] = '\0';
        return true;
    }

    bool BuildViewsRequest(const Config& config, const Session& session,
                           http::Request& out, char* error, int errorSize)
    {
        memset(&out, 0, sizeof(out));

        if (session.accessToken[0] == '\0')
        {
            SetError(error, errorSize, "NO ACCESS TOKEN");
            return false;
        }

        if (session.userId[0] == '\0')
        {
            SetError(error, errorSize, "NO USER ID");
            return false;
        }

        CopyText(out.method, sizeof(out.method), "GET");
        CopyText(out.host, sizeof(out.host), config.host);
        out.port = config.port;

        char path[sizeof(out.path)];
        int length = 0;
        path[0] = '\0';
        if (!AppendText(path, sizeof(path), length, config.basePath) ||
            !AppendText(path, sizeof(path), length, "/UserViews?userId=") ||
            !AppendText(path, sizeof(path), length, session.userId))
        {
            SetError(error, errorSize, "VIEWS PATH TOO LONG");
            return false;
        }
        CopyText(out.path, sizeof(out.path), path);

        char auth[384];
        _snprintf(auth, sizeof(auth) - 1,
                  "MediaBrowser Client=\"%s\", Device=\"%s\", DeviceId=\"%s\", "
                  "Version=\"%s\", Token=\"%s\"",
                  ClientName(), DeviceName(), DeviceId(), ClientVersion(),
                  session.accessToken);
        auth[sizeof(auth) - 1] = '\0';

        http::SetHeader(out, "Accept", "application/json");
        http::SetHeader(out, "Authorization", auth);
        http::SetHeader(out, "X-Emby-Authorization", auth);

        if (error != 0 && errorSize > 0)
            error[0] = '\0';
        return true;
    }

    bool ParseViewsResponse(const http::Response& response, Libraries& out,
                            char* error, int errorSize)
    {
        out.count = 0;
        out.truncated = false;

        if (response.status == 401 || response.status == 403)
        {
            SetError(error, errorSize, "SESSION REJECTED");
            return false;
        }

        if (response.status != 200)
        {
            char detail[48];
            _snprintf(detail, sizeof(detail) - 1, "HTTP %d", response.status);
            detail[sizeof(detail) - 1] = '\0';
            SetError(error, errorSize, detail);
            return false;
        }

        DocumentMemory memory;
        if (memory.document == 0)
        {
            SetError(error, errorSize, "OUT OF MEMORY");
            return false;
        }

        if (!json::Parse(response.body, response.bodyLength, *memory.document))
        {
            char detail[96];
            _snprintf(detail, sizeof(detail) - 1, "PARSE: %s",
                      memory.document->error);
            detail[sizeof(detail) - 1] = '\0';
            SetError(error, errorSize, detail);
            return false;
        }

        const json::Document& document = *memory.document;
        const json::Value* root = json::Root(document);
        const json::Value* items = json::Member(document, root, "Items");
        if (!json::IsType(items, json::TypeArray))
        {
            SetError(error, errorSize, "NO ITEMS ARRAY");
            return false;
        }

        const int itemCount = json::Count(document, items);
        for (int i = 0; i < itemCount; ++i)
        {
            const json::Value* item = json::Item(document, items, i);
            if (!json::IsType(item, json::TypeObject))
                continue;

            const json::Value* name = json::Member(document, item, "Name");
            if (!json::IsType(name, json::TypeString))
                continue;

            const char* text = json::String(document, name);
            if (text[0] == '\0')
                continue;

            if (out.count >= kMaxLibraries)
            {
                out.truncated = true;
                break;
            }

            CopyText(out.names[out.count], kMaxLibraryName, text);
            const json::Value* id = json::Member(document, item, "Id");
            if (json::IsType(id, json::TypeString))
                CopyText(out.ids[out.count], kMaxLibraryId,
                         json::String(document, id));
            ++out.count;
        }

        if (error != 0 && errorSize > 0)
            error[0] = '\0';
        return true;
    }

    bool BuildItemsRequest(const Config& config, const Session& session,
                           const char* parentId, http::Request& out,
                           char* error, int errorSize)
    {
        memset(&out, 0, sizeof(out));
        if (session.accessToken[0] == '\0')
        {
            SetError(error, errorSize, "NO ACCESS TOKEN");
            return false;
        }
        if (session.userId[0] == '\0')
        {
            SetError(error, errorSize, "NO USER ID");
            return false;
        }
        CopyText(out.method, sizeof(out.method), "GET");
        CopyText(out.host, sizeof(out.host), config.host);
        out.port = config.port;

        char path[sizeof(out.path)];
        int length = 0;
        path[0] = '\0';
        if (!AppendText(path, sizeof(path), length, config.basePath) ||
            !AppendText(path, sizeof(path), length, "/Items?userId=") ||
            !AppendText(path, sizeof(path), length, session.userId))
        {
            SetError(error, errorSize, "ITEMS PATH TOO LONG");
            return false;
        }
        if (parentId != 0 && parentId[0] != '\0')
        {
            if (!AppendText(path, sizeof(path), length, "&parentId=") ||
                !AppendText(path, sizeof(path), length, parentId))
            {
                SetError(error, errorSize, "ITEMS PATH TOO LONG");
                return false;
            }
        }
        if (!AppendText(path, sizeof(path), length, "&Fields=Path"))
        {
            SetError(error, errorSize, "ITEMS PATH TOO LONG");
            return false;
        }
        CopyText(out.path, sizeof(out.path), path);

        char auth[384];
        _snprintf(auth, sizeof(auth) - 1,
                  "MediaBrowser Client=\"%s\", Device=\"%s\", DeviceId=\"%s\", "
                  "Version=\"%s\", Token=\"%s\"",
                  ClientName(), DeviceName(), DeviceId(), ClientVersion(),
                  session.accessToken);
        auth[sizeof(auth) - 1] = '\0';
        http::SetHeader(out, "Accept", "application/json");
        http::SetHeader(out, "Authorization", auth);
        http::SetHeader(out, "X-Emby-Authorization", auth);
        return true;
    }

    bool BuildResumeRequest(const Config& config, const Session& session,
                            http::Request& out, char* error, int errorSize)
    {
        memset(&out, 0, sizeof(out));
        if (error != 0 && errorSize > 0) error[0] = '\0';
        if (session.accessToken[0] == '\0')
        {
            SetError(error, errorSize, "NO ACCESS TOKEN");
            return false;
        }
        if (session.userId[0] == '\0')
        {
            SetError(error, errorSize, "NO USER ID");
            return false;
        }
        CopyText(out.method, sizeof(out.method), "GET");
        CopyText(out.host, sizeof(out.host), config.host);
        out.port = config.port;
        char path[sizeof(out.path)];
        int length = 0;
        path[0] = '\0';
        if (!AppendText(path, sizeof(path), length, config.basePath) ||
            !AppendText(path, sizeof(path), length, "/UserItems/Resume?userId=") ||
            !AppendText(path, sizeof(path), length, session.userId) ||
            // Video only, no image tags or total count: keeps 24 full DTOs
            // well inside the 64 KiB body / JSON arena caps. Names verified
            // in Jellyfin ItemsController.cs GetResumeItems.
            !AppendText(path, sizeof(path), length,
                        "&Limit=24&MediaTypes=Video&EnableImages=false"
                        "&EnableTotalRecordCount=false"))
        {
            SetError(error, errorSize, "RESUME PATH TOO LONG");
            return false;
        }
        CopyText(out.path, sizeof(out.path), path);
        char auth[384];
        _snprintf(auth, sizeof(auth) - 1,
                  "MediaBrowser Client=\"%s\", Device=\"%s\", DeviceId=\"%s\", "
                  "Version=\"%s\", Token=\"%s\"",
                  ClientName(), DeviceName(), DeviceId(), ClientVersion(),
                  session.accessToken);
        auth[sizeof(auth) - 1] = '\0';
        http::SetHeader(out, "Accept", "application/json");
        http::SetHeader(out, "Authorization", auth);
        http::SetHeader(out, "X-Emby-Authorization", auth);
        return true;
    }

    bool ParseItemsResponse(const http::Response& response, Items& out,
                            char* error, int errorSize)
    {
        memset(&out, 0, sizeof(out));
        if (response.status != 200)
        {
            SetError(error, errorSize, "ITEMS HTTP ERROR");
            return false;
        }
        DocumentMemory memory;
        if (memory.document == 0)
        {
            SetError(error, errorSize, "OUT OF MEMORY");
            return false;
        }
        if (!json::Parse(response.body, response.bodyLength, *memory.document))
        {
            SetError(error, errorSize, "ITEMS PARSE ERROR");
            return false;
        }
        const json::Document& document = *memory.document;
        const json::Value* items = json::Member(document, json::Root(document),
                                                 "Items");
        if (!json::IsType(items, json::TypeArray))
        {
            SetError(error, errorSize, "NO ITEMS ARRAY");
            return false;
        }
        const int count = json::Count(document, items);
        for (int i = 0; i < count; ++i)
        {
            const json::Value* item = json::Item(document, items, i);
            if (!json::IsType(item, json::TypeObject)) continue;
            const json::Value* name = json::Member(document, item, "Name");
            if (!json::IsType(name, json::TypeString)) continue;
            if (out.count >= kMaxItems) { out.truncated = true; break; }
            CopyText(out.names[out.count], kMaxItemName,
                     json::String(document, name));
            const json::Value* id = json::Member(document, item, "Id");
            if (json::IsType(id, json::TypeString))
                CopyText(out.ids[out.count], kMaxLibraryId,
                         json::String(document, id));
            const json::Value* type = json::Member(document, item, "Type");
            if (json::IsType(type, json::TypeString))
                CopyText(out.types[out.count], kMaxItemType,
                         json::String(document, type));
            const json::Value* series = json::Member(document, item, "SeriesName");
            if (json::IsType(series, json::TypeString))
                CopyText(out.series[out.count], kMaxItemName,
                         json::String(document, series));
            const json::Value* season = json::Member(document, item, "ParentIndexNumber");
            out.season[out.count] = json::IsType(season, json::TypeNumber)
                                    ? (int)season->number : -1;
            const json::Value* episode = json::Member(document, item, "IndexNumber");
            out.episode[out.count] = json::IsType(episode, json::TypeNumber)
                                     ? (int)episode->number : -1;
            ++out.count;
        }
        return true;
    }

    void UppercaseCopy(char* dest, int destSize, const char* source)
    {
        if (dest == 0 || destSize <= 0)
            return;

        if (source == 0)
        {
            dest[0] = '\0';
            return;
        }

        int i = 0;
        for (; source[i] != '\0' && i < destSize - 1; ++i)
        {
            char c = source[i];
            if (c >= 'a' && c <= 'z')
                c = (char)(c - 'a' + 'A');
            dest[i] = c;
        }
        dest[i] = '\0';
    }

    namespace
    {
        int MapTransportError(const char* error)
        {
            if (strncmp(error, "TIMEOUT", 7) == 0)
                return ErrorTimeout;
            if (strncmp(error, "NETWORK", 7) == 0 ||
                strncmp(error, "NO IP", 5) == 0)
                return ErrorNetworkNotReady;
            if (strncmp(error, "RESPONSE TOO LARGE", 18) == 0)
                return ErrorTooLarge;
            if (strncmp(error, "REQUEST TOO LONG", 16) == 0)
                return ErrorRequestTooLong;
            return ErrorConnect;
        }
    }

    Client::Client()
        : transport(0), lastError(ErrorNone)
    {
        memset(&config, 0, sizeof(config));
        memset(&session, 0, sizeof(session));
        memset(&libraries, 0, sizeof(libraries));
        lastDetail[0] = '\0';
    }

    void Client::SetError(int error, const char* detail)
    {
        lastError = error;
        CopyText(lastDetail, sizeof(lastDetail),
                 detail != 0 ? detail : ErrorText(error));
    }

    void Client::ClearSession()
    {
        memset(&session, 0, sizeof(session));
        memset(&libraries, 0, sizeof(libraries));
    }

    bool Client::Authenticate()
    {
        ClearSession();
        lastError = ErrorNone;
        lastDetail[0] = '\0';

        if (transport == 0)
        {
            SetError(ErrorConnect, "HTTP TRANSPORT UNAVAILABLE");
            return false;
        }

        http::Request request;
        char error[128];
        if (!BuildAuthRequest(config, request, error, sizeof(error)))
        {
            SetError(ErrorRequestTooLong, error);
            return false;
        }

        http::Response response;
        if (!transport->Perform(request, response, error, sizeof(error)))
        {
            SetError(MapTransportError(error), error);
            return false;
        }

        if (response.truncated)
        {
            SetError(ErrorTooLarge, "RESPONSE TOO LARGE");
            return false;
        }

        if (!ParseAuthResponse(response, session, error, sizeof(error)))
        {
            if (response.status == 401 || response.status == 403)
                SetError(ErrorBadCredentials, error);
            else if (response.status != 200)
                SetError(ErrorHttpStatus, error);
            else
                SetError(ErrorParse, error);
            return false;
        }

        lastError = ErrorNone;
        lastDetail[0] = '\0';
        return true;
    }

    bool Client::FetchLibraries()
    {
        lastError = ErrorNone;
        lastDetail[0] = '\0';
        memset(&libraries, 0, sizeof(libraries));

        if (transport == 0)
        {
            SetError(ErrorConnect, "HTTP TRANSPORT UNAVAILABLE");
            return false;
        }

        http::Request request;
        char error[128];
        if (!BuildViewsRequest(config, session, request, error, sizeof(error)))
        {
            SetError(ErrorRequestTooLong, error);
            return false;
        }

        http::Response response;
        if (!transport->Perform(request, response, error, sizeof(error)))
        {
            SetError(MapTransportError(error), error);
            return false;
        }

        if (response.truncated)
        {
            SetError(ErrorTooLarge, "RESPONSE TOO LARGE");
            return false;
        }

        if (!ParseViewsResponse(response, libraries, error, sizeof(error)))
        {
            if (response.status == 401 || response.status == 403)
                SetError(ErrorBadCredentials, error);
            else if (response.status != 200)
                SetError(ErrorHttpStatus, error);
            else
                SetError(ErrorParse, error);
            return false;
        }

        lastError = ErrorNone;
        lastDetail[0] = '\0';
        return true;
    }
}
