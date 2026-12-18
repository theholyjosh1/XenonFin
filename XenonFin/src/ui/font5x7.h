#ifndef XENONFIN_UI_FONT5X7_H
#define XENONFIN_UI_FONT5X7_H

namespace ui
{
    // Printable subset: ASCII 32 (' ') through 95 ('_'). Lowercase input is
    // mapped to uppercase by Glyph(); unsupported characters map to '?'.
    // The extra glyphs cover '\' and '_' so game:\ paths are readable.
    const int kFontFirstChar = 32;
    const int kFontLastChar  = 95;

    extern const unsigned char kFont5x7[64][7];

    const unsigned char* Glyph(char c);
}

#endif // XENONFIN_UI_FONT5X7_H
