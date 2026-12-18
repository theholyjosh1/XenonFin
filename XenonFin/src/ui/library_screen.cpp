// library_screen.cpp - Phase 2 main screen (portable UI layer).
//
// Shows the Jellyfin server, the signed-in user and the library names returned
// by GET /UserViews. Every element is positioned relative to the safe rectangle
// from Phase 1.2, so calibration still moves the whole layout. The 5x7 font is
// uppercase-only, so library names are uppercased here; the network layer logs
// them exactly as the server sent them.

#include "screen_model.h"

#include <stdio.h>
#include <string.h>

namespace
{
    void UpperTruncated(char* out, int outSize, const char* source, int maxChars)
    {
        if (out == NULL || outSize <= 0)
            return;

        if (source == NULL)
            source = "";

        const int limit = (maxChars < outSize - 1) ? maxChars : outSize - 1;
        int written = 0;

        for (int i = 0; source[i] != '\0' && written < limit; ++i)
        {
            char c = source[i];
            if (c >= 'a' && c <= 'z')
                c = (char)(c - 'a' + 'A');
            out[written++] = c;
        }

        if (source[written] != '\0' && written >= 2)
        {
            out[written - 2] = '.';
            out[written - 1] = '.';
        }

        out[written] = '\0';
    }

    // Wraps on spaces into at most maxLines lines. Overlong words are split.
    int AddWrapped(ui::ScreenModel& out, int x, int y, int scale,
                   unsigned int color, int maxWidth, int maxLines,
                   const char* text)
    {
        const int maxChars = maxWidth / (6 * scale);
        if (maxChars < 4)
            return y;

        char line[96];
        int lineLength = 0;
        int lines = 0;
        line[0] = '\0';

        const char* p = text;
        while (*p != '\0' && lines < maxLines)
        {
            while (*p == ' ')
                ++p;
            if (*p == '\0')
                break;

            const char* word = p;
            while (*p != '\0' && *p != ' ')
                ++p;
            int wordLength = (int)(p - word);

            while (wordLength > 0 && lines < maxLines)
            {
                const int room = maxChars - lineLength;
                const int space = (lineLength > 0) ? 1 : 0;

                if (lineLength > 0 && wordLength + space > room)
                {
                    line[lineLength] = '\0';
                    ui::AddText(out, x, y, scale, color, "%s", line);
                    y += 7 * scale + 8;
                    ++lines;
                    lineLength = 0;
                    line[0] = '\0';

                    if (lines >= maxLines)
                        break;
                    continue;
                }

                if (space && lineLength + 1 < (int)sizeof(line))
                {
                    line[lineLength++] = ' ';
                    line[lineLength] = '\0';
                }

                int take = wordLength;
                const int available = maxChars - lineLength;
                if (take > available)
                    take = available;

                for (int i = 0; i < take; ++i)
                {
                    if (lineLength < (int)sizeof(line) - 1)
                        line[lineLength++] = word[i];
                }
                line[lineLength] = '\0';

                word += take;
                wordLength -= take;
            }
        }

        if (lineLength > 0 && lines < maxLines)
        {
            line[lineLength] = '\0';
            ui::AddText(out, x, y, scale, color, "%s", line);
            y += 7 * scale + 8;
            ++lines;
        }

        return y;
    }
}

namespace ui
{
    void BuildLibraryScreen(const InputSnapshot& input,
                            const SafeInsets& insets,
                            const char* buildConfig,
                            const char* videoInfo,
                            int screenWidth,
                            int screenHeight,
                            const LibraryView& view,
                            ScreenModel& out)
    {
        (void)input;
        (void)videoInfo;

        out.lineCount = 0;
        out.rectCount = 0;

        const SafeRect safe = SafeRectFromInsets(insets, screenWidth, screenHeight);

        // 2 px outline: 1 px horizontal lines flicker on a 480i CRT.
        AddBox(out, safe.x, safe.y, safe.w, safe.h, 2, ColorYellow);

        const int margin = 8;
        const int left = safe.x + margin;
        const int contentWidth = safe.w - margin * 2;
        const int scale = 2;
        const int lineStep = 7 * scale + 8;
        const int titleScale = (contentWidth >= 500) ? 4 : 3;

        // Bottom-up: two footer lines, then up to two status lines.
        const int exitY = safe.y + safe.h - 7 * 2 - 10;
        const int calibrateY = exitY - lineStep;
        const int statusY2 = calibrateY - lineStep;
        const int statusY1 = statusY2 - lineStep;
        const int listLastY = statusY1 - lineStep;

        int y = safe.y + 8;

        AddTextFitted(out, left, y, titleScale, ColorCyan, contentWidth,
                      "XENONFIN PHASE 2 %s", buildConfig);
        y += 7 * titleScale + 10;

        AddTextFitted(out, left, y, scale, ColorWhite, contentWidth,
                      "SERVER: %s",
                      view.server != NULL && view.server[0] != '\0'
                          ? view.server : "(NOT CONFIGURED)");
        y += lineStep;

        char userName[64];
        if (view.userName != NULL && view.userName[0] != '\0')
            UpperTruncated(userName, sizeof(userName), view.userName,
                           contentWidth / (6 * scale));
        else
            strcpy(userName, "(NOT SIGNED IN)");

        AddTextFitted(out, left, y, scale, ColorWhite, contentWidth,
                      "USER: %s", userName);
        y += lineStep;

        AddTextFitted(out, left, y, scale, ColorWhite, contentWidth,
                      "SAFE: L%d T%d R%d B%d",
                      insets.left, insets.top, insets.right, insets.bottom);
        y += lineStep;

        if (view.settingsStatus != NULL && view.settingsStatus[0] != '\0')
        {
            AddTextFitted(out, left, y, scale, StatusColor(view.settingsStatus),
                          contentWidth, "%s", view.settingsStatus);
            y += lineStep;
        }

        AddTextFitted(out, left, y, scale, ColorGray, contentWidth,
                      "LIBRARIES:");
        y += lineStep;

        // Library list.
        if (view.stage == LibraryReady)
        {
            if (view.libraryCount <= 0 || view.libraryNames == NULL)
            {
                AddTextFitted(out, left, y, scale, ColorYellow, contentWidth,
                              "NO LIBRARIES FOUND");
                y += lineStep;
            }
            else
            {
                int available = 0;
                if (y <= listLastY)
                    available = (listLastY - y) / lineStep + 1;

                int shown = view.libraryCount;
                const int maxChars = contentWidth / (6 * scale) - 4;
                if (shown > available)
                    shown = available;

                // If entries must be dropped, keep one line for "+N MORE".
                if (shown < view.libraryCount && available > 1)
                    shown = available - 1;

                for (int i = 0; i < shown; ++i)
                {
                    char name[96];
                    UpperTruncated(name, sizeof(name), view.libraryNames[i],
                                   maxChars);

                    AddText(out, left, y, scale, ColorWhite, "%d. %s",
                            i + 1, name);
                    y += lineStep;
                }

                const int hidden = view.libraryCount - shown;
                if (hidden > 0 && y <= listLastY)
                {
                    AddTextFitted(out, left, y, scale, ColorGray, contentWidth,
                                  "+ %d MORE", hidden);
                    y += lineStep;
                }
                else if (view.librariesTruncated && y <= listLastY)
                {
                    AddTextFitted(out, left, y, scale, ColorGray, contentWidth,
                                  "+ MORE ON SERVER");
                    y += lineStep;
                }
            }
        }

        // Status block: up to two wrapped lines, red on failure.
        char status[192];
        unsigned int statusColor = ColorYellow;

        switch (view.stage)
        {
        case LibraryIdle:
            strcpy(status, "PRESS A TO CONNECT");
            break;
        case LibraryReadingConfig:
            strcpy(status, "READING JELLYFIN.INI");
            break;
        case LibraryConnecting:
            strcpy(status, "CONNECTING");
            break;
        case LibraryAuthenticating:
            strcpy(status, "AUTHENTICATING");
            break;
        case LibraryLoading:
            strcpy(status, "LOADING LIBRARIES");
            break;
        case LibraryReady:
            if (view.libraryCount > 0)
                _snprintf(status, sizeof(status) - 1, "OK - %d LIBRARIES",
                          view.libraryCount);
            else
                strcpy(status, "OK - NO LIBRARIES");
            status[sizeof(status) - 1] = '\0';
            statusColor = ColorGreen;
            break;
        case LibraryFailed:
        default:
            _snprintf(status, sizeof(status) - 1, "ERROR: %s",
                      view.detail != NULL && view.detail[0] != '\0'
                          ? view.detail : "UNKNOWN");
            status[sizeof(status) - 1] = '\0';
            statusColor = ColorRed;
            break;
        }

        AddWrapped(out, left, statusY1, scale, statusColor, contentWidth, 2,
                   status);

        if (view.stage == LibraryFailed)
            AddTextFitted(out, left, calibrateY, scale, ColorYellow,
                          contentWidth, "A: RETRY   START: CALIBRATE");
        else
            AddTextFitted(out, left, calibrateY, scale, ColorWhite,
                          contentWidth, "START: CALIBRATE SAFE AREA");

        AddTextFitted(out, left, exitY, scale, ColorWhite, contentWidth,
                      "EXIT: HOLD BACK+START");
    }
}
