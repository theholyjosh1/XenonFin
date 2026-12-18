// calibration_state.cpp - portable state machine for the calibration screen.
//
// Edge mode moves the selected edge: D-pad left always moves that edge toward
// the left/top of the screen and D-pad right toward the right/bottom, so the
// geometry matches the direction pressed. Move mode translates the whole
// rectangle without changing its size.

#include "calibration_state.h"

namespace
{
    void ApplyMovement(ui::CalibrationState& state,
                       unsigned int movement,
                       int step,
                       int screenWidth,
                       int screenHeight)
    {
        int horizontal = 0;
        int vertical = 0;

        if (movement & ui::ButtonDpadLeft)
            horizontal = -1;
        else if (movement & ui::ButtonDpadRight)
            horizontal = 1;

        if (movement & ui::ButtonDpadUp)
            vertical = -1;
        else if (movement & ui::ButtonDpadDown)
            vertical = 1;

        if (state.mode == ui::ModeMove)
        {
            if (horizontal == 0 && vertical == 0)
                return;

            const ui::SafeRect rect = ui::CalibrationRect(state, screenWidth, screenHeight);
            const ui::SafeRect moved = ui::MoveSafeRect(rect,
                                                       horizontal * step,
                                                       vertical * step,
                                                       screenWidth,
                                                       screenHeight);
            state.insets = ui::InsetsFromRect(moved, screenWidth, screenHeight);
            return;
        }

        // Edge mode only uses left/right, so the d-pad can select the edge
        // with up/down without conflicting with movement.
        if (horizontal == 0)
            return;

        int delta = horizontal * step;

        // Growing the right/bottom inset moves that edge toward the screen
        // centre, which is the opposite screen direction.
        if (state.selectedEdge == ui::EdgeRight ||
            state.selectedEdge == ui::EdgeBottom)
            delta = -delta;

        state.insets = ui::AdjustEdge(state.insets,
                                      state.selectedEdge,
                                      delta,
                                      screenWidth,
                                      screenHeight);
    }
}

namespace ui
{
    void CalibrationBegin(CalibrationState& state,
                          const SafeInsets& current,
                          int screenWidth,
                          int screenHeight)
    {
        state.mode = ModeEdge;
        state.selectedEdge = EdgeLeft;
        state.insets = ClampInsets(current, screenWidth, screenHeight);
        state.origin = state.insets;
        state.previousButtons = 0;
        state.repeatButtons = 0;
        state.repeatStartMs = 0;
        state.repeatLastMs = 0;
    }

    void CalibrationToggleMode(CalibrationState& state)
    {
        state.mode = (state.mode == ModeEdge) ? ModeMove : ModeEdge;
        state.repeatButtons = 0;
    }

    void CalibrationReset(CalibrationState& state,
                          int screenWidth,
                          int screenHeight)
    {
        state.insets = ClampInsets(DefaultInsets(), screenWidth, screenHeight);
        state.repeatButtons = 0;
    }

    void CalibrationCancel(CalibrationState& state)
    {
        state.insets = state.origin;
        state.repeatButtons = 0;
    }

    void CalibrationUpdate(CalibrationState& state,
                           unsigned int buttons,
                           unsigned int nowMs,
                           int screenWidth,
                           int screenHeight)
    {
        // Edge selection: up/down on press, only in EDGE mode.
        if (state.mode == ModeEdge)
        {
            const unsigned int selection = buttons & (ButtonDpadUp | ButtonDpadDown);
            const unsigned int newPress = selection & ~state.previousButtons;

            if ((newPress & ButtonDpadUp) != 0)
                state.selectedEdge = (state.selectedEdge + EdgeCount - 1) % EdgeCount;
            else if ((newPress & ButtonDpadDown) != 0)
                state.selectedEdge = (state.selectedEdge + 1) % EdgeCount;
        }

        const unsigned int movement = (state.mode == ModeEdge)
            ? (buttons & (ButtonDpadLeft | ButtonDpadRight))
            : (buttons & (ButtonDpadLeft | ButtonDpadRight |
                          ButtonDpadUp | ButtonDpadDown));

        const int step = ((buttons & ButtonRightShoulder) != 0)
                       ? kFastStepPixels : 1;

        if (movement == 0)
        {
            state.repeatButtons = 0;
        }
        else if (movement != state.repeatButtons)
        {
            // First press acts at once, without waiting for the repeat delay.
            state.repeatButtons = movement;
            state.repeatStartMs = nowMs;
            state.repeatLastMs = nowMs;
            ApplyMovement(state, movement, step, screenWidth, screenHeight);
        }
        else if ((nowMs - state.repeatStartMs) >= kRepeatDelayMs &&
                 (nowMs - state.repeatLastMs) >= kRepeatIntervalMs)
        {
            state.repeatLastMs = nowMs;
            ApplyMovement(state, movement, step, screenWidth, screenHeight);
        }

        state.previousButtons = buttons;
    }

    SafeRect CalibrationRect(const CalibrationState& state,
                             int screenWidth,
                             int screenHeight)
    {
        return SafeRectFromInsets(state.insets, screenWidth, screenHeight);
    }

    const char* CalibrationModeName(int mode)
    {
        return (mode == ModeMove) ? "MOVE" : "EDGE";
    }
}
