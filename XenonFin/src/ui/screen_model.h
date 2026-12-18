// screen_model.h - portable screen description (UI layer).
//
// The platform renderer turns this into D3D quads. Nothing here may include
// XDK headers or types.

#ifndef XENONFIN_UI_SCREEN_MODEL_H
#define XENONFIN_UI_SCREEN_MODEL_H

#include "safe_rect.h"
#include "api/jellyfin.h"

namespace ui
{
    // Logical buttons. The digital values match XInput's wButtons bits so the
    // platform layer can map them directly; the trigger bits are extra.
    enum ButtonMask
    {
        ButtonDpadUp        = 0x0001,
        ButtonDpadDown      = 0x0002,
        ButtonDpadLeft      = 0x0004,
        ButtonDpadRight     = 0x0008,
        ButtonStart         = 0x0010,
        ButtonBack          = 0x0020,
        ButtonLeftThumb     = 0x0040,
        ButtonRightThumb    = 0x0080,
        ButtonLeftShoulder  = 0x0100,
        ButtonRightShoulder = 0x0200,
        ButtonGuide         = 0x0800,
        ButtonA             = 0x1000,
        ButtonB             = 0x2000,
        ButtonX             = 0x4000,
        ButtonY             = 0x8000,
        ButtonLeftTrigger   = 0x10000,
        ButtonRightTrigger  = 0x20000
    };

    struct InputSnapshot
    {
        bool          connected;
        int           slot;
        unsigned int  buttons;
        unsigned char leftTrigger;
        unsigned char rightTrigger;
    };

    struct TextLine
    {
        char          text[96];
        int           x;
        int           y;
        int           scale;
        unsigned int  color;   // 0x00RRGGBB, portable
    };

    struct Rect
    {
        int           x;
        int           y;
        int           width;
        int           height;
        unsigned int  color;
        int           thickness;
    };

    // The calibration screen draws a ruler tick at every 8 screen pixels, so
    // it needs many small rectangles: 384 leaves headroom over the ~290 used.
    const int kMaxTextLines = 96;
    const int kMaxRects     = 384;

    struct ScreenModel
    {
        TextLine lines[kMaxTextLines];
        int      lineCount;
        Rect     rects[kMaxRects];
        int      rectCount;
    };

    const unsigned int ColorWhite  = 0xFFFFFF;
    const unsigned int ColorYellow = 0xFFFF00;
    const unsigned int ColorGreen  = 0x40FF40;
    const unsigned int ColorRed    = 0xFF4040;
    const unsigned int ColorCyan   = 0x40FFFF;
    const unsigned int ColorGray   = 0x808080;
    const unsigned int ColorOrange = 0xFFA040;

    inline const char* ButtonName(unsigned int button)
    {
        switch (button)
        {
        case ButtonDpadUp:        return "UP";
        case ButtonDpadDown:      return "DOWN";
        case ButtonDpadLeft:      return "LEFT";
        case ButtonDpadRight:     return "RIGHT";
        case ButtonStart:         return "START";
        case ButtonBack:          return "BACK";
        case ButtonLeftThumb:     return "L3";
        case ButtonRightThumb:    return "R3";
        case ButtonLeftShoulder:  return "LB";
        case ButtonRightShoulder: return "RB";
        case ButtonGuide:         return "GUIDE";
        case ButtonA:             return "A";
        case ButtonB:             return "B";
        case ButtonX:             return "X";
        case ButtonY:             return "Y";
        case ButtonLeftTrigger:   return "LT";
        case ButtonRightTrigger:  return "RT";
        default:                  return "?";
        }
    }

    struct CalibrationState; // calibration_state.h

    // Layout helpers shared by the screens. Text advance is 6*scale pixels,
    // glyph height 7*scale, with a 1-2 px shadow added by the renderer.
    int  TextWidth(const char* text, int scale);
    void AddText(ScreenModel& out, int x, int y, int scale,
                 unsigned int color, const char* fmt, ...);
    // Same, but shrinks the scale until the formatted text fits maxWidth.
    void AddTextFitted(ScreenModel& out, int x, int y, int desiredScale,
                       unsigned int color, int maxWidth, const char* fmt, ...);
    // Green for SAVED/LOADED, red for SAVE FAILED, yellow for USING DEFAULTS.
    unsigned int StatusColor(const char* status);
    void AddBox(ScreenModel& out, int x, int y, int width, int height,
                int thickness, unsigned int color);
    void AddBar(ScreenModel& out, int x, int y, int width, int height,
                unsigned int color);

    // Fills a platform-independent description of the hello screen. Every
    // element is positioned relative to the safe rectangle.
    void BuildHelloScreen(const InputSnapshot& input,
                          const SafeInsets& insets,
                          const char* buildConfig,
                          const char* videoInfo,
                          int screenWidth,
                          int screenHeight,
                          const char* statusLine,
                          ScreenModel& out);

    // Fills a platform-independent description of the Phase 2 screen: server
    // identity, connection status and the library names from Jellyfin.
    enum LibraryStage
    {
        LibraryIdle = 0,
        LibraryReadingConfig,
        LibraryConnecting,
        LibraryAuthenticating,
        LibraryLoading,
        LibraryReady,
        LibraryFailed
    };

    struct LibraryView
    {
        int                     stage;      // LibraryStage
        const char*             detail;     // short status/error text
        const char*             server;
        const char*             userName;
        const char (*libraryNames)[jellyfin::kMaxLibraryName]; // NULL until loaded
        int                     libraryCount;
        bool                    librariesTruncated;
        unsigned int            elapsedMs;
        const char*             settingsStatus; // Phase 1.2 save/load notice
    };

    void BuildLibraryScreen(const InputSnapshot& input,
                            const SafeInsets& insets,
                            const char* buildConfig,
                            const char* videoInfo,
                            int screenWidth,
                            int screenHeight,
                            const LibraryView& view,
                            ScreenModel& out);

    // Fills the calibration screen: safe rectangle, edge rulers with numbers,
    // corner brackets, live inset values and the current mode/status.
    void BuildCalibrationScreen(const CalibrationState& calibration,
                                const InputSnapshot& input,
                                int screenWidth,
                                int screenHeight,
                                const char* statusLine,
                                ScreenModel& out);
}

#endif // XENONFIN_UI_SCREEN_MODEL_H
