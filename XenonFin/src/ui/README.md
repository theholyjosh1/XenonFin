# UI layer

This directory holds screens, layout, input focus, and drawing commands.

Rules:

- Consumes the portable API layer and abstract platform services.
- Must not call Jellyfin endpoints or XDK APIs directly.
- Must be replaceable without editing `src/api` or `src/platform`.

Files:

- `safe_rect.h/.cpp` - safe-area geometry: four insets in pixels, minimum
  400x300 rectangle, clamping, move/adjust helpers.
- `settings_text.h/.cpp` - text format and parser for the settings ini.
- `calibration_state.h/.cpp` - EDGE/MOVE calibration state machine, hold to
  repeat, reset/cancel.
- `screen_model.h` + `screen_build.cpp` - screen description consumed by the
  platform renderer, plus text/rect helpers.
- `hello_screen.cpp` - Phase 1 hello/diagnostic screen, kept for reference; the
  Phase 2 main screen does not use it.
- `library_screen.cpp` - Phase 2 main screen: server/user, connection status,
  library names, retry hint, all inside the safe rectangle.
- `calibration_screen.cpp` - rulers, safe rectangle, brackets, live values.
- `font5x7.h/.cpp` - embedded 5x7 bitmap font (ASCII 32-90).

All geometry is integer pixels against the 640x480 backbuffer. Horizontal lines
are never 1 px: the console output is 480i and 1 px lines flicker.
