// settings_file.h - safe-area settings persisted on the console (platform).
//
// The file is <XEX folder>\xenonfin.ini, i.e. the "game:\xenonfin.ini" device
// path. Both the read and the write side mirror the installed XDK samples:
//   * LoadFile()  - Samples\Common\AtgUtil.cpp:351  CreateFile(..., GENERIC_READ,
//                   0, NULL, OPEN_EXISTING, 0, NULL) then ReadFile/CloseHandle
//   * SaveFile()  - Samples\Common\AtgUtil.cpp:472  CreateFile(..., GENERIC_WRITE,
//                   0, NULL, CREATE_ALWAYS, 0, NULL) then WriteFile/CloseHandle
//   * game:\ path - Samples\Common\AtgXime.cpp:452 writes
//                   "game:\\media\\user.dic" with fopen_s(..., "wb"), so the
//                   folder the title was launched from is writable storage.
// No other device name is used: the SDK headers/samples contain no writable
// "hdd:" path (the only other drive letter, D:\, is the CRT _P_tmpdir in
// include\xbox\stdio.h:73 and is not a documented title save location).
//
// If the XEX folder is not writable the save fails and the caller shows the
// Win32 error instead of silently pretending to have saved.

#ifndef XENONFIN_PLATFORM_SETTINGS_FILE_H
#define XENONFIN_PLATFORM_SETTINGS_FILE_H

#include "ui/safe_rect.h"

namespace settings_file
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
        int  status;      // LoadStatus
        char path[64];    // file that was used, empty if none
        char detail[96];  // short uppercase reason for the on-screen status
    };

    struct SaveReport
    {
        bool ok;
        char path[64];
        char detail[96];  // reason when ok is false
    };

    // Path tried by Load() and Save(). Exposed for logging/screens.
    const char* Path();

    // Reads the file, parses and clamps the insets. On any problem the caller's
    // insets are left untouched (defaults) and the report says why.
    LoadReport Load(ui::SafeInsets& insets, int screenWidth, int screenHeight);

    // Writes the insets to the settings path.
    SaveReport Save(const ui::SafeInsets& insets);
}

#endif // XENONFIN_PLATFORM_SETTINGS_FILE_H
