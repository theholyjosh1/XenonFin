// jellyfin_file.cpp - Jellyfin credentials read from the console (platform).
//
// Same CreateFileA/ReadFile sequence as settings_file.cpp, which uses the
// ATG::LoadFile pattern from Samples\Common\AtgUtil.cpp:351.

#include <xtl.h>

#include <stdio.h>
#include <string.h>

#include "jellyfin_file.h"

namespace
{
    const char* const kConfigPath = "game:\\jellyfin.ini";
    const int kConfigMaxBytes = 2048;

    void CopyText(char* dest, int destSize, const char* source)
    {
        if (dest == NULL || destSize <= 0)
            return;

        if (source == NULL)
        {
            dest[0] = '\0';
            return;
        }

        int i = 0;
        for (; source[i] != '\0' && i < destSize - 1; ++i)
            dest[i] = source[i];
        dest[i] = '\0';
    }

    void FormatError(char* dest, int destSize, const char* prefix, DWORD error)
    {
        if (dest == NULL || destSize <= 0)
            return;

        _snprintf(dest, (size_t)destSize - 1, "%s %u", prefix, (unsigned int)error);
        dest[destSize - 1] = '\0';
    }

    // Shared by Load() and LoadConnectTimeout(). Fills the report on failure.
    bool ReadText(char* text, int capacity, jellyfin_file::LoadReport& report)
    {
        report.status = jellyfin_file::LoadStatusMissing;
        CopyText(report.path, sizeof(report.path), kConfigPath);
        CopyText(report.detail, sizeof(report.detail), "NO FILE");

        HANDLE handle = CreateFileA(kConfigPath,
                                    GENERIC_READ,
                                    0,
                                    NULL,
                                    OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL,
                                    NULL);
        if (handle == INVALID_HANDLE_VALUE)
        {
            const DWORD error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
                return false;

            report.status = jellyfin_file::LoadStatusUnreadable;
            FormatError(report.detail, sizeof(report.detail), "OPEN ERROR", error);
            return false;
        }

        DWORD bytesRead = 0;
        const BOOL readOk = ReadFile(handle, text, (DWORD)capacity - 1,
                                     &bytesRead, NULL);
        const DWORD readError = readOk ? 0 : GetLastError();
        CloseHandle(handle);

        if (!readOk)
        {
            report.status = jellyfin_file::LoadStatusUnreadable;
            FormatError(report.detail, sizeof(report.detail),
                        "READ ERROR", readError);
            return false;
        }

        if (bytesRead >= (DWORD)capacity - 1)
        {
            report.status = jellyfin_file::LoadStatusCorrupt;
            CopyText(report.detail, sizeof(report.detail), "FILE TOO BIG");
            return false;
        }

        text[bytesRead] = '\0';
        return true;
    }
}

namespace jellyfin_file
{
    const char* Path()
    {
        return kConfigPath;
    }

    LoadReport Load(config_text::JellyfinFields& fields)
    {
        LoadReport report;
        char text[kConfigMaxBytes];

        if (!ReadText(text, (int)sizeof(text), report))
            return report;

        char error[96];
        if (!config_text::ParseJellyfin(text, fields, error, sizeof(error)))
        {
            report.status = LoadStatusCorrupt;
            CopyText(report.detail, sizeof(report.detail),
                     error[0] != '\0' ? error : "BAD CONTENT");
            return report;
        }

        report.status = LoadStatusLoaded;
        CopyText(report.detail, sizeof(report.detail), "LOADED");
        return report;
    }

    TimeoutReport LoadConnectTimeout()
    {
        TimeoutReport out;
        out.timeoutMs = config_text::kDefaultConnectTimeoutMs;
        out.specified = false;
        out.adjusted = false;
        out.fileFound = false;
        CopyText(out.detail, sizeof(out.detail), "NO FILE");

        char text[kConfigMaxBytes];
        LoadReport report;
        if (!ReadText(text, (int)sizeof(text), report))
        {
            CopyText(out.detail, sizeof(out.detail), report.detail);
            return out;
        }

        out.fileFound = true;
        config_text::ParseConnectTimeout(text, out.timeoutMs,
                                         out.specified, out.adjusted);
        CopyText(out.detail, sizeof(out.detail), "LOADED");
        return out;
    }
}
