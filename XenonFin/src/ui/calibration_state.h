// calibration_state.h - portable state machine for the safe-area calibration
// screen (UI layer).
//
// The platform layer feeds it the button mask and a millisecond timestamp; it
// owns the mode, the selected edge, hold-to-repeat and the clamped insets. No
// XDK headers or types.

#ifndef XENONFIN_UI_CALIBRATION_STATE_H
#define XENONFIN_UI_CALIBRATION_STATE_H

#include "screen_model.h"
#include "safe_rect.h"

namespace ui
{
    enum CalibrationMode
    {
        ModeEdge = 0,
        ModeMove = 1
    };

    struct CalibrationState
    {
        int              mode;
        int              selectedEdge;
        SafeInsets       insets;    // working copy, edited live
        SafeInsets       origin;    // restored by B (cancel)
        unsigned int     previousButtons;
        unsigned int     repeatButtons;
        unsigned int     repeatStartMs;
        unsigned int     repeatLastMs;
    };

    // Hold-to-repeat: one step immediately, then after a short delay, then a
    // steady stream. RB multiplies the step.
    const unsigned int kRepeatDelayMs    = 320;
    const unsigned int kRepeatIntervalMs = 80;
    const int          kFastStepPixels   = 8;

    void CalibrationBegin(CalibrationState& state,
                          const SafeInsets& current,
                          int screenWidth,
                          int screenHeight);

    void CalibrationToggleMode(CalibrationState& state);
    void CalibrationReset(CalibrationState& state,
                          int screenWidth,
                          int screenHeight);
    void CalibrationCancel(CalibrationState& state);

    void CalibrationUpdate(CalibrationState& state,
                           unsigned int buttons,
                           unsigned int nowMs,
                           int screenWidth,
                           int screenHeight);

    SafeRect CalibrationRect(const CalibrationState& state,
                             int screenWidth,
                             int screenHeight);

    const char* CalibrationModeName(int mode);
}

#endif // XENONFIN_UI_CALIBRATION_STATE_H
