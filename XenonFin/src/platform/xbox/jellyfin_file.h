// jellyfin_file.h - Jellyfin credentials read from the console (platform layer).
//
// The file is <XEX folder>\jellyfin.ini, i.e. "game:\jellyfin.ini", the same
// storage location Phase 1.2 verified for xenonfin.ini. The parser lives in the
// portable layer (api/config_text.*); this file only does the CreateFileA/
// ReadFile work, mirroring settings_file.cpp.

#ifndef XENONFIN_PLATFORM_JELLYFIN_FILE_H
#define XENONFIN_PLATFORM_JELLYFIN_FILE_H

#include "api/config_text.h"

namespace jellyfin_file
{
    enum LoadStatus
    {
        LoadStatusLoaded = 0,
        LoadStatusMissing,
        LoadStatusUnreadable,
        LoadStatusCorrupt
    };

    struct LoadReport
    {
        int  status;       // LoadStatus
        char path[64];
        char detail[96];   // short uppercase reason
    };

    struct TimeoutReport
    {
        int  timeoutMs;      // effective value, always in range
        bool specified;      // connect_timeout_ms was present
        bool adjusted;       // invalid value or clamped
        bool fileFound;      // false when jellyfin.ini is missing/unreadable
        char detail[96];
    };

    const char* Path();

    // Reads and parses the file. Server/username/password are filled only on
    // success. The contents (especially the password) are never logged.
    LoadReport Load(config_text::JellyfinFields& fields);

    // Phase 2.1 probes: reads only connect_timeout_ms, so a probe still runs
    // when the credentials are missing or wrong.
    TimeoutReport LoadConnectTimeout();
}

#endif // XENONFIN_PLATFORM_JELLYFIN_FILE_H
