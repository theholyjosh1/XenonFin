// settings_text.h - portable text format for the safe-area settings file.
//
// The file is a tiny "key=value" ini. Parsing and formatting live here so the
// format can be tested and reused without any XDK file API.

#ifndef XENONFIN_UI_SETTINGS_TEXT_H
#define XENONFIN_UI_SETTINGS_TEXT_H

#include "safe_rect.h"

namespace ui
{
    // Upper bound for the formatted file. The real file is under 200 bytes.
    const int kSettingsTextSize = 512;

    // Parses left/top/right/bottom from text. Missing keys, unknown text or a
    // malformed value return false; the caller then uses defaults. Values are
    // returned unclamped - call ClampInsets() afterwards.
    bool ParseInsets(const char* text, SafeInsets& out);

    // Writes the ini text with a short header. Returns false if outSize is too
    // small or the value does not fit.
    bool FormatInsets(char* out, int outSize, const SafeInsets& insets);
}

#endif // XENONFIN_UI_SETTINGS_TEXT_H
