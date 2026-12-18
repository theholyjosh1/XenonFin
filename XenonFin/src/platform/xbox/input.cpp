// input.cpp - Xbox 360 controller polling for the platform layer.
//
// XInputGetState and the XINPUT_STATE layout are verified in xbox.h and
// xinputdefs.h. The first connected pad in slots 0-3 is used.

#include <xtl.h>

#include "input.h"
#include "xlog.h"

namespace
{
    const DWORD kExitHoldMs = 500;
    const unsigned int kDigitalMask = 0xFBFF; // all XInput button bits except 0x0400

    const unsigned int kLoggedButtons[] =
    {
        ui::ButtonDpadUp,
        ui::ButtonDpadDown,
        ui::ButtonDpadLeft,
        ui::ButtonDpadRight,
        ui::ButtonStart,
        ui::ButtonBack,
        ui::ButtonLeftThumb,
        ui::ButtonRightThumb,
        ui::ButtonLeftShoulder,
        ui::ButtonRightShoulder,
        ui::ButtonGuide,
        ui::ButtonA,
        ui::ButtonB,
        ui::ButtonX,
        ui::ButtonY,
        ui::ButtonLeftTrigger,
        ui::ButtonRightTrigger
    };

    bool         s_havePrevious = false;
    bool         s_previousConnected = false;
    int          s_previousSlot = -1;
    unsigned int s_previousButtons = 0;
    DWORD        s_comboStart = 0;
    bool         s_exitLogged = false;

    void LogButtonChanges(unsigned int previous, unsigned int current)
    {
        const unsigned int changed = previous ^ current;
        if (changed == 0)
            return;

        for (unsigned int i = 0;
             i < sizeof(kLoggedButtons) / sizeof(kLoggedButtons[0]);
             ++i)
        {
            const unsigned int mask = kLoggedButtons[i];
            if ((changed & mask) == 0)
                continue;

            if ((current & mask) != 0)
                XLOG_INFO("Button %s pressed", ui::ButtonName(mask));
            else
                XLOG_INFO("Button %s released", ui::ButtonName(mask));
        }
    }
}

namespace input
{
    void Init()
    {
        s_havePrevious = false;
        s_previousConnected = false;
        s_previousSlot = -1;
        s_previousButtons = 0;
        s_comboStart = 0;
        s_exitLogged = false;

        XLOG_INFO("Input ready: polling controller slots 0-3, exit = Back+Start (hold %u ms)",
                  (unsigned int)kExitHoldMs);
    }

    void Poll(ui::InputSnapshot& out, bool& exitRequested)
    {
        exitRequested = false;

        XINPUT_STATE state;
        ZeroMemory(&state, sizeof(state));

        DWORD slot = 0xFFFFFFFF;
        for (DWORD i = 0; i < 4; ++i)
        {
            ZeroMemory(&state, sizeof(state));
            if (XInputGetState(i, &state) == ERROR_SUCCESS)
            {
                slot = i;
                break;
            }
        }

        out.connected = (slot != 0xFFFFFFFF);
        out.slot = out.connected ? (int)slot : -1;
        out.buttons = 0;
        out.leftTrigger = 0;
        out.rightTrigger = 0;

        if (out.connected)
        {
            out.buttons = (unsigned int)state.Gamepad.wButtons & kDigitalMask;
            out.leftTrigger = state.Gamepad.bLeftTrigger;
            out.rightTrigger = state.Gamepad.bRightTrigger;

            if (out.leftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD)
                out.buttons |= ui::ButtonLeftTrigger;
            if (out.rightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD)
                out.buttons |= ui::ButtonRightTrigger;
        }

        if (!s_havePrevious ||
            out.connected != s_previousConnected ||
            out.slot != s_previousSlot)
        {
            if (out.connected)
                XLOG_INFO("Controller connected on slot %d", out.slot);
            else if (s_previousConnected)
                XLOG_WARN("Controller disconnected");

            s_havePrevious = true;
            s_previousConnected = out.connected;
            s_previousSlot = out.slot;
            s_previousButtons = 0;
            s_comboStart = 0;
            s_exitLogged = false;
        }

        if (!out.connected)
        {
            s_previousButtons = 0;
            s_comboStart = 0;
            s_exitLogged = false;
            return;
        }

        LogButtonChanges(s_previousButtons, out.buttons);
        s_previousButtons = out.buttons;

        const unsigned int comboMask = ui::ButtonBack | ui::ButtonStart;
        const bool comboHeld = (out.buttons & comboMask) == comboMask;

        if (comboHeld)
        {
            const DWORD now = GetTickCount();

            if (s_comboStart == 0)
            {
                s_comboStart = now;
                XLOG_INFO("Exit combo Back+Start armed; hold for %u ms",
                          (unsigned int)kExitHoldMs);
            }
            else if (!s_exitLogged && (now - s_comboStart) >= kExitHoldMs)
            {
                s_exitLogged = true;
                XLOG_INFO("Exit combo Back+Start fired (held %u ms)",
                          (unsigned int)kExitHoldMs);
                exitRequested = true;
            }
        }
        else
        {
            if (s_comboStart != 0 && !s_exitLogged)
                XLOG_INFO("Exit combo cancelled");

            s_comboStart = 0;
            s_exitLogged = false;
        }
    }
}
