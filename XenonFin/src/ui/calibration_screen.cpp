// calibration_screen.cpp - safe-area calibration screen (portable UI layer).
//
// Draws the safe rectangle, a ruler on all four screen edges (a tick every
// 8 px, a number every 32 px), corner brackets and the live values. All lines
// are at least 2 px thick because the console output is 480i and 1 px
// horizontal lines flicker.

#include "calibration_state.h"

#include <stdio.h>
#include <string.h>

namespace
{
    const int kMinorTickLength   = 8;
    const int kMajorTickLength   = 14;
    const int kTickThickness     = 2;
    const int kRulerNumberScale  = 2;
    const int kCornerArm          = 12;
    const int kSelectedEdgeWidth  = 4;

    // Ruler numbers are text, so the renderer always draws them above the safe
    // rect outline: a 2 px border crossing a digit stays readable.
    const int kRulerZone = 60;

    void AddTick(ui::ScreenModel& out, int x, int y, int width, int height,
                 bool major)
    {
        ui::AddBar(out, x, y, width, height,
                   major ? ui::ColorWhite : ui::ColorGray);
    }

    void AddNumber(ui::ScreenModel& out, int x, int y, int value)
    {
        ui::AddText(out, x, y, kRulerNumberScale, ui::ColorWhite, "%d", value);
    }

    // Vertical rulers: ticks point inward from the top and bottom edges.
    void AddHorizontalRulers(ui::ScreenModel& out, int screenWidth, int screenHeight)
    {
        for (int x = 0; x <= screenWidth; x += 8)
        {
            const bool major = (x % 32) == 0;
            const int length = major ? kMajorTickLength : kMinorTickLength;

            int px = x;
            if (px > screenWidth - kTickThickness)
                px = screenWidth - kTickThickness;

            AddTick(out, px, 0, kTickThickness, length, major);
            AddTick(out, px, screenHeight - length, kTickThickness, length, major);
        }

        // Numbers every 32 px, staggered over two rows so three-digit labels
        // do not collide: multiples of 64 on the first row, 32 off on the
        // second. The final edge value is skipped because it would clip.
        const int topRowA = kMajorTickLength + 2;
        const int topRowB = topRowA + 16;
        const int bottomRowA = screenHeight - kMajorTickLength - 30;
        const int bottomRowB = screenHeight - kMajorTickLength - 16;

        for (int x = 0; x < screenWidth; x += 32)
        {
            const bool firstRow = (x % 64) == 0;
            const int width = ui::TextWidth("000", kRulerNumberScale);
            int labelX = x;
            if (labelX > screenWidth - width)
                labelX = screenWidth - width;

            AddNumber(out, labelX, firstRow ? topRowA : topRowB, x);
            AddNumber(out, labelX, firstRow ? bottomRowA : bottomRowB, x);
        }
    }

    // Horizontal rulers: ticks point inward from the left and right edges.
    void AddVerticalRulers(ui::ScreenModel& out, int screenWidth, int screenHeight)
    {
        for (int y = 0; y <= screenHeight; y += 8)
        {
            const bool major = (y % 32) == 0;
            const int length = major ? kMajorTickLength : kMinorTickLength;

            int py = y;
            if (py > screenHeight - kTickThickness)
                py = screenHeight - kTickThickness;

            AddTick(out, 0, py, length, kTickThickness, major);
            AddTick(out, screenWidth - length, py, length, kTickThickness, major);
        }

        for (int y = 32; y < screenHeight; y += 32)
        {
            const int labelY = y - 7;
            const int width = ui::TextWidth("000", kRulerNumberScale);

            AddNumber(out, kMajorTickLength + 4, labelY, y);
            AddNumber(out, screenWidth - kMajorTickLength - 4 - width, labelY, y);
        }
    }

    void AddCornerBrackets(ui::ScreenModel& out, const ui::SafeRect& rect)
    {
        // Two 2 px bars per corner, drawn just inside the rectangle.
        const unsigned int color = ui::ColorCyan;

        ui::AddBar(out, rect.x, rect.y, kCornerArm, 2, color);
        ui::AddBar(out, rect.x, rect.y, 2, kCornerArm, color);

        ui::AddBar(out, rect.x + rect.w - kCornerArm, rect.y, kCornerArm, 2, color);
        ui::AddBar(out, rect.x + rect.w - 2, rect.y, 2, kCornerArm, color);

        ui::AddBar(out, rect.x, rect.y + rect.h - 2, kCornerArm, 2, color);
        ui::AddBar(out, rect.x, rect.y + rect.h - kCornerArm, 2, kCornerArm, color);

        ui::AddBar(out, rect.x + rect.w - kCornerArm, rect.y + rect.h - 2,
                   kCornerArm, 2, color);
        ui::AddBar(out, rect.x + rect.w - 2, rect.y + rect.h - kCornerArm,
                   2, kCornerArm, color);
    }

    void HighlightEdge(ui::ScreenModel& out, const ui::SafeRect& rect, int edge)
    {
        const unsigned int color = ui::ColorRed;

        switch (edge)
        {
        case ui::EdgeLeft:
            ui::AddBar(out, rect.x, rect.y, kSelectedEdgeWidth, rect.h, color);
            break;
        case ui::EdgeTop:
            ui::AddBar(out, rect.x, rect.y, rect.w, kSelectedEdgeWidth, color);
            break;
        case ui::EdgeRight:
            ui::AddBar(out, rect.x + rect.w - kSelectedEdgeWidth, rect.y,
                       kSelectedEdgeWidth, rect.h, color);
            break;
        case ui::EdgeBottom:
            ui::AddBar(out, rect.x, rect.y + rect.h - kSelectedEdgeWidth,
                       rect.w, kSelectedEdgeWidth, color);
            break;
        default:
            break;
        }
    }

    void AddInfoBlock(ui::ScreenModel& out,
                      const ui::CalibrationState& calibration,
                      const ui::InputSnapshot& input,
                      const ui::SafeRect& rect,
                      int screenWidth,
                      const char* statusLine)
    {
        const int margin = 8;

        // Stay inside the safe rectangle but also clear of the four ruler
        // strips: with the default 32 px left inset the raw rect edge would sit
        // under the left ruler numbers.
        int x = rect.x + margin;
        if (x < kRulerZone)
            x = kRulerZone;

        int right = rect.x + rect.w - margin;
        if (right > screenWidth - kRulerZone)
            right = screenWidth - kRulerZone;

        int width = right - x;
        if (width < 120)
            width = 120;

        // Keep clear of the top ruler numbers when the top inset is small.
        int y = rect.y + 8;
        if (y < 56)
            y = 56;

        const int scale = 2;
        const int step = 7 * scale + 8;

        ui::AddTextFitted(out, x, y, 3, ui::ColorCyan, width, "CALIBRATION");
        y += 7 * 3 + 8;

        ui::AddTextFitted(out, x, y, scale, ui::ColorWhite, width,
                          "MODE: %s  (X TO CHANGE)",
                          ui::CalibrationModeName(calibration.mode));
        y += step;

        if (calibration.mode == ui::ModeEdge)
        {
            ui::AddTextFitted(out, x, y, scale, ui::ColorRed, width,
                              "EDGE: %s", ui::EdgeName(calibration.selectedEdge));
            y += step;

            ui::AddTextFitted(out, x, y, scale, ui::ColorWhite, width,
                              "UP/DOWN: EDGE  L/R: MOVE  RB: X8");
            y += step;
        }
        else
        {
            ui::AddTextFitted(out, x, y, scale, ui::ColorCyan, width,
                              "RECT MOVES AS A WHOLE");
            y += step;

            ui::AddTextFitted(out, x, y, scale, ui::ColorWhite, width,
                              "D-PAD: MOVE 1 PX  RB: 8 PX");
            y += step;
        }

        ui::AddTextFitted(out, x, y, scale, ui::ColorYellow, width,
                          "L %d  T %d  R %d  B %d",
                          calibration.insets.left, calibration.insets.top,
                          calibration.insets.right, calibration.insets.bottom);
        y += step;

        ui::AddTextFitted(out, x, y, scale, ui::ColorYellow, width,
                          "AREA: X%d Y%d %dX%d", rect.x, rect.y, rect.w, rect.h);
        y += step;

        ui::AddTextFitted(out, x, y, scale, ui::ColorWhite, width,
                          "Y: RESET  A: SAVE  B: CANCEL");
        y += step;

        if (input.connected)
            ui::AddTextFitted(out, x, y, scale, ui::ColorGreen, width,
                              "PAD: SLOT %d", input.slot);
        else
            ui::AddTextFitted(out, x, y, scale, ui::ColorRed, width,
                              "PAD: DISCONNECTED");
        y += step;

        if (statusLine != NULL && statusLine[0] != '\0')
        {
            ui::AddTextFitted(out, x, y, scale, ui::StatusColor(statusLine),
                              width, "%s", statusLine);
            y += step;
        }

        ui::AddTextFitted(out, x, y, scale, ui::ColorGray, width,
                          "BACK+START: EXIT");
    }
}

namespace ui
{
    void BuildCalibrationScreen(const CalibrationState& calibration,
                                const InputSnapshot& input,
                                int screenWidth,
                                int screenHeight,
                                const char* statusLine,
                                ScreenModel& out)
    {
        out.lineCount = 0;
        out.rectCount = 0;

        AddHorizontalRulers(out, screenWidth, screenHeight);
        AddVerticalRulers(out, screenWidth, screenHeight);

        const SafeRect rect = CalibrationRect(calibration, screenWidth, screenHeight);

        // 2 px outline; 1 px lines flicker on a 480i CRT.
        AddBox(out, rect.x, rect.y, rect.w, rect.h, 2, ColorYellow);
        AddCornerBrackets(out, rect);

        if (calibration.mode == ModeEdge)
            HighlightEdge(out, rect, calibration.selectedEdge);
        else
            AddBox(out, rect.x + 2, rect.y + 2, rect.w - 4, rect.h - 4,
                   2, ColorCyan);

        AddInfoBlock(out, calibration, input, rect, screenWidth, statusLine);
    }
}
