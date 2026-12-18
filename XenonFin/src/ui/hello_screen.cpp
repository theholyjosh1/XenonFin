// hello_screen.cpp - Phase 1.2 hello screen description (portable UI layer).
//
// This file must stay free of XDK headers and platform types. Every element is
// positioned relative to the safe rectangle, so moving or resizing the safe
// area in the calibration screen moves this text with it.

#include "screen_model.h"

#include <stdio.h>
#include <string.h>

namespace
{
    void AppendToken(char* out, unsigned int outSize,
                     unsigned int& length, const char* token)
    {
        if (length >= outSize - 1)
            return;

        if (length != 0)
        {
            out[length++] = ' ';
            out[length] = '\0';
        }

        for (unsigned int i = 0; token[i] != '\0' && length < outSize - 1; ++i)
            out[length++] = token[i];

        out[length] = '\0';
    }

    void FormatButtons(const ui::InputSnapshot& input, char* out, unsigned int outSize)
    {
        static const unsigned int kOrder[] =
        {
            ui::ButtonA, ui::ButtonB, ui::ButtonX, ui::ButtonY,
            ui::ButtonDpadUp, ui::ButtonDpadDown, ui::ButtonDpadLeft, ui::ButtonDpadRight,
            ui::ButtonLeftShoulder, ui::ButtonRightShoulder,
            ui::ButtonLeftTrigger, ui::ButtonRightTrigger,
            ui::ButtonStart, ui::ButtonBack,
            ui::ButtonLeftThumb, ui::ButtonRightThumb, ui::ButtonGuide
        };

        out[0] = '\0';
        unsigned int length = 0;

        for (unsigned int i = 0; i < sizeof(kOrder) / sizeof(kOrder[0]); ++i)
        {
            if ((input.buttons & kOrder[i]) != 0)
                AppendToken(out, outSize, length, ui::ButtonName(kOrder[i]));
        }

        if (length == 0)
        {
            strncpy(out, "NONE", outSize - 1);
            out[outSize - 1] = '\0';
        }
    }

    // Wraps the button list into the width of the safe rectangle, keeping a
    // "BUTTONS:" prefix on the first line.
    void AddButtonLines(ui::ScreenModel& out,
                        const ui::InputSnapshot& input,
                        int x, int& y, int scale, int lineStep,
                        int maxChars, int lastY, unsigned int color)
    {
        char buttons[96];
        FormatButtons(input, buttons, sizeof(buttons));

        char line[96];
        line[0] = '\0';
        unsigned int length = 0;

        const char* prefix = "BUTTONS:";
        for (const char* p = prefix; *p != '\0' && length < sizeof(line) - 1; ++p)
            line[length++] = *p;
        line[length] = '\0';

        const char* p = buttons;
        while (*p != '\0' && y <= lastY)
        {
            while (*p == ' ')
                ++p;
            if (*p == '\0')
                break;

            const char* token = p;
            while (*p != '\0' && *p != ' ')
                ++p;
            const int tokenLength = (int)(p - token);

            const bool empty = (length == 0);
            const int extra = (empty ? 0 : 1) + tokenLength;

            if (!empty && length + extra > (unsigned int)maxChars)
            {
                ui::AddText(out, x, y, scale, color, "%s", line);
                y += lineStep;
                line[0] = '\0';
                length = 0;
            }

            if (length > 0)
            {
                line[length++] = ' ';
                line[length] = '\0';
            }

            for (int i = 0; i < tokenLength && length < sizeof(line) - 1; ++i)
                line[length++] = token[i];
            line[length] = '\0';
        }

        if (length > 0 && y <= lastY)
        {
            ui::AddText(out, x, y, scale, color, "%s", line);
            y += lineStep;
        }
    }
}
namespace ui
{
    void BuildHelloScreen(const InputSnapshot& input,
                          const SafeInsets& insets,
                          const char* buildConfig,
                          const char* videoInfo,
                          int screenWidth,
                          int screenHeight,
                          const char* statusLine,
                          ScreenModel& out)
    {
        out.lineCount = 0;
        out.rectCount = 0;

        const SafeRect safe = SafeRectFromInsets(insets, screenWidth, screenHeight);

        // 2 px outline: 1 px horizontal lines flicker on a 480i CRT.
        AddBox(out, safe.x, safe.y, safe.w, safe.h, 2, ColorYellow);

        const int margin = 8;
        const int left = safe.x + margin;
        const int contentWidth = safe.w - margin * 2;

        // Drop to scale 2 when the user shrinks the safe area, so the layout
        // still fits the minimum 400x300 rectangle.
        const int bodyScale = (safe.h >= 400 && safe.w >= 520) ? 3 : 2;
        const int lineStep = 7 * bodyScale + 8;
        const int titleScale = (bodyScale == 3) ? 4 : 3;

        const int statusY = safe.y + safe.h - 7 * 2 - 10;
        const int exitY = statusY - lineStep;
        const int calibrateY = exitY - lineStep;

        int y = safe.y + 8;

        AddTextFitted(out, left, y, titleScale, ColorCyan, contentWidth,
                      "XENONFIN PHASE 1.2");
        y += 7 * titleScale + 10;

        AddTextFitted(out, left, y, bodyScale, ColorWhite, contentWidth,
                      "VIDEO: %dX%d 4:3", screenWidth, screenHeight);
        y += lineStep;

        AddTextFitted(out, left, y, bodyScale, ColorWhite, contentWidth,
                      "DISPLAY: %s", videoInfo);
        y += lineStep;

        AddTextFitted(out, left, y, bodyScale, ColorYellow, contentWidth,
                      "BUILD: %s", buildConfig);
        y += lineStep;

        AddTextFitted(out, left, y, bodyScale, ColorYellow, contentWidth,
                      "SAFE: L%d T%d R%d B%d",
                      insets.left, insets.top, insets.right, insets.bottom);
        y += lineStep;

        AddTextFitted(out, left, y, bodyScale, ColorWhite, contentWidth,
                      "AREA: X%d Y%d %dX%d", safe.x, safe.y, safe.w, safe.h);
        y += lineStep;

        if (input.connected)
            AddTextFitted(out, left, y, bodyScale, ColorGreen, contentWidth,
                          "PAD: SLOT %d CONNECTED", input.slot);
        else
            AddTextFitted(out, left, y, bodyScale, ColorRed, contentWidth,
                          "PAD: DISCONNECTED");
        y += lineStep;

        const int maxChars = contentWidth / (6 * bodyScale);
        AddButtonLines(out, input, left, y, bodyScale, lineStep,
                       maxChars, calibrateY - lineStep, ColorCyan);

        AddTextFitted(out, left, calibrateY, bodyScale, ColorWhite, contentWidth,
                      "START: CALIBRATE SAFE AREA");
        AddTextFitted(out, left, exitY, bodyScale, ColorWhite, contentWidth,
                      "EXIT: HOLD BACK+START");

        if (statusLine != NULL && statusLine[0] != '\0')
        {
            AddTextFitted(out, left, statusY, 2, StatusColor(statusLine),
                          contentWidth, "%s", statusLine);
        }
    }
}
