// settings_file.cpp - safe-area settings persisted on the console (platform).
//
// CreateFileA/ReadFile/WriteFile with a "game:\" path are the exact file APIs
// the installed XDK samples use (see settings_file.h for the line references).

#include <xtl.h>

#include <stdio.h>
#include <string.h>

#include "settings_file.h"
#include "ui/settings_text.h"

namespace
{
    // File next to the XEX. Samples\Common\AtgXime.cpp:452 writes a file under
    // "game:\media" with fopen_s(..., "wb"), which is why this is writable.
    const char* const kSettingsPath = "game:\\xenonfin.ini";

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
}

namespace settings_file
{
    const char* Path()
    {
        return kSettingsPath;
    }

    LoadReport Load(ui::SafeInsets& insets, int screenWidth, int screenHeight)
    {
        LoadReport report;
        report.status = LoadStatusMissing;
        CopyText(report.path, sizeof(report.path), kSettingsPath);
        CopyText(report.detail, sizeof(report.detail), "NO FILE");

        // Same open/read sequence as ATG::LoadFile (Samples\Common\AtgUtil.cpp).
        HANDLE handle = CreateFileA(kSettingsPath,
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
                return report;

            report.status = LoadStatusUnreadable;
            FormatError(report.detail, sizeof(report.detail), "OPEN ERROR", error);
            return report;
        }

        char text[ui::kSettingsTextSize];
        DWORD bytesRead = 0;
        const BOOL readOk = ReadFile(handle,
                                     text,
                                     (DWORD)sizeof(text) - 1,
                                     &bytesRead,
                                     NULL);
        const DWORD readError = readOk ? 0 : GetLastError();
        CloseHandle(handle);

        if (!readOk)
        {
            report.status = LoadStatusUnreadable;
            FormatError(report.detail, sizeof(report.detail),
                        "READ ERROR", readError);
            return report;
        }

        if (bytesRead >= sizeof(text) - 1)
        {
            report.status = LoadStatusCorrupt;
            CopyText(report.detail, sizeof(report.detail), "FILE TOO BIG");
            return report;
        }

        text[bytesRead] = '\0';

        ui::SafeInsets parsed;
        if (!ui::ParseInsets(text, parsed))
        {
            report.status = LoadStatusCorrupt;
            CopyText(report.detail, sizeof(report.detail), "BAD CONTENT");
            return report;
        }

        insets = ui::ClampInsets(parsed, screenWidth, screenHeight);
        report.status = LoadStatusLoaded;
        CopyText(report.detail, sizeof(report.detail), "LOADED");
        return report;
    }

    SaveReport Save(const ui::SafeInsets& insets)
    {
        SaveReport report;
        report.ok = false;
        CopyText(report.path, sizeof(report.path), kSettingsPath);
        CopyText(report.detail, sizeof(report.detail), "FORMAT FAILED");

        char text[ui::kSettingsTextSize];
        if (!ui::FormatInsets(text, sizeof(text), insets))
            return report;

        const DWORD length = (DWORD)strlen(text);

        // Same open/write sequence as ATG::SaveFile (Samples\Common\AtgUtil.cpp).
        HANDLE handle = CreateFileA(kSettingsPath,
                                    GENERIC_WRITE,
                                    0,
                                    NULL,
                                    CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL,
                                    NULL);
        if (handle == INVALID_HANDLE_VALUE)
        {
            FormatError(report.detail, sizeof(report.detail),
                        "OPEN ERROR", GetLastError());
            return report;
        }

        DWORD written = 0;
        const BOOL writeOk = WriteFile(handle, text, length, &written, NULL);
        const DWORD writeError = writeOk ? 0 : GetLastError();
        CloseHandle(handle);

        if (!writeOk)
        {
            FormatError(report.detail, sizeof(report.detail),
                        "WRITE ERROR", writeError);
            return report;
        }

        if (written != length)
        {
            CopyText(report.detail, sizeof(report.detail), "SHORT WRITE");
            return report;
        }

        report.ok = true;
        CopyText(report.detail, sizeof(report.detail), "SAVED");
        return report;
    }
}
