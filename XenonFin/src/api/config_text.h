// config_text.h - portable parser for jellyfin.ini.
//
// Format (key=value, one per line, comments with ; or #):
//
//     server=http://192.0.2.10:8096
//     username=myuser
//     password=mysecret
//
// Tolerant of spaces, mixed case keys, CRLF/LF and a UTF-8 BOM. Values may be
// quoted; quotes are stripped. A password may contain '=' (only the first one
// separates key and value). XDK-free so it can be tested on the desktop.

#ifndef XENONFIN_API_CONFIG_TEXT_H
#define XENONFIN_API_CONFIG_TEXT_H

namespace config_text
{
    // Phase 2.1: optional key connect_timeout_ms. The parser clamps to this
    // range so a typo cannot make the UI wait forever or give up instantly.
    const int kDefaultConnectTimeoutMs = 10000;
    const int kMinConnectTimeoutMs     = 1000;
    const int kMaxConnectTimeoutMs     = 30000;

    struct JellyfinFields
    {
        char server[160];
        char username[64];
        char password[96];
        int  connectTimeoutMs;   // effective value, always in range
        bool timeoutSpecified;   // the ini contained connect_timeout_ms
        bool timeoutAdjusted;    // value was invalid or had to be clamped
    };

    // Returns false and fills error when a required key is missing or a value
    // is empty. field values are NUL-terminated.
    bool ParseJellyfin(const char* text, JellyfinFields& out,
                       char* error, int errorSize);

    // Scans only connect_timeout_ms. Used by the Phase 2.1 probes, which need
    // the timeout but not credentials. Never fails: a missing key or an
    // unreadable value yields the default and sets the flags accordingly.
    void ParseConnectTimeout(const char* text, int& timeoutMs,
                             bool& specified, bool& adjusted);
}

#endif // XENONFIN_API_CONFIG_TEXT_H
