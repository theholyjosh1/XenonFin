// main.cpp - XenonFin Xbox 360 entry point (platform layer).
//
// Phase 2: the main screen shows the Jellyfin connection status and the
// library names returned by the server. All HTTP work runs on the net_job
// worker thread, so the render loop and input stay responsive. Start still
// opens the Phase 1.2 safe-area calibration screen, A saves it, B cancels and
// Back+Start exits.

#include <xtl.h>

#include <stdarg.h>
#include <stdio.h>

#include "input.h"
#include "net_job.h"
#include "renderer.h"
#include "settings_file.h"
#include "xlog.h"

#include "ui/calibration_state.h"
#include "ui/safe_rect.h"
#include "ui/screen_model.h"

#if defined(_DEBUG)
static const char* kBuildConfig = "DEBUG";
#else
static const char* kBuildConfig = "RELEASE";
#endif

namespace
{
    const int kScreenWidth  = ui::kScreenWidth;
    const int kScreenHeight = ui::kScreenHeight;

    enum Screen
    {
        ScreenMain = 0,
        ScreenCalibration = 1
    };

    void SetStatus(char* buffer, int size, const char* fmt, ...)
    {
        if (buffer == NULL || size <= 0)
            return;

        va_list args;
        va_start(args, fmt);
        _vsnprintf(buffer, (size_t)size - 1, fmt, args);
        va_end(args);

        buffer[size - 1] = '\0';
    }

    int MapStage(int stage)
    {
        switch (stage)
        {
        case net_job::StageIdle:             return ui::LibraryIdle;
        case net_job::StageReadingConfig:    return ui::LibraryReadingConfig;
        case net_job::StageStartingNetwork:  return ui::LibraryConnecting;
        case net_job::StageAuthenticating:   return ui::LibraryAuthenticating;
        case net_job::StageLoadingLibraries: return ui::LibraryLoading;
        case net_job::StageReady:            return ui::LibraryReady;
        case net_job::StageFailed:           return ui::LibraryFailed;
        default:                             return ui::LibraryIdle;
        }
    }
}

int __cdecl main()
{
    xlog::Init("XenonFin");
    XLOG_INFO("XenonFin Phase 2 start (config=%s)", kBuildConfig);

    XVIDEO_MODE videoMode;
    ZeroMemory(&videoMode, sizeof(videoMode));
    XGetVideoMode(&videoMode);

    XLOG_INFO("Video mode: display %ux%u, %s, interlaced=%d, hidef=%d, refresh=%.2f, standard=%u",
              (unsigned int)videoMode.dwDisplayWidth,
              (unsigned int)videoMode.dwDisplayHeight,
              videoMode.fIsWideScreen ? "widescreen" : "4:3",
              videoMode.fIsInterlaced ? 1 : 0,
              videoMode.fIsHiDef ? 1 : 0,
              videoMode.RefreshRate,
              (unsigned int)videoMode.VideoStandard);

    // Safe area: defaults first, then the saved file if it is usable.
    ui::SafeInsets insets = ui::DefaultInsets();
    char status[96];
    SetStatus(status, sizeof(status), "USING DEFAULTS");

    const settings_file::LoadReport load =
        settings_file::Load(insets, kScreenWidth, kScreenHeight);

    if (load.status == settings_file::LoadStatusLoaded)
    {
        SetStatus(status, sizeof(status), "LOADED SAFE AREA");
        XLOG_INFO("Settings loaded from %s: L%d T%d R%d B%d",
                  load.path, insets.left, insets.top, insets.right, insets.bottom);
    }
    else
    {
        if (load.status == settings_file::LoadStatusCorrupt)
            SetStatus(status, sizeof(status), "USING DEFAULTS (CORRUPT FILE)");
        else if (load.status == settings_file::LoadStatusUnreadable)
            SetStatus(status, sizeof(status), "USING DEFAULTS (%s)", load.detail);
        else
            SetStatus(status, sizeof(status), "USING DEFAULTS (NO FILE)");

        XLOG_WARN("Settings not loaded (status=%d, path='%s', detail='%s'); defaults L%d T%d R%d B%d",
                  load.status,
                  load.path[0] != '\0' ? load.path : "(none)",
                  load.detail,
                  insets.left, insets.top, insets.right, insets.bottom);
    }

    {
        const ui::SafeRect rect = ui::SafeRectFromInsets(insets, kScreenWidth, kScreenHeight);
        XLOG_INFO("Safe area: L%d T%d R%d B%d -> X%d Y%d %dX%d",
                  insets.left, insets.top, insets.right, insets.bottom,
                  rect.x, rect.y, rect.w, rect.h);
    }

    if (!renderer::Init((unsigned int)kScreenWidth, (unsigned int)kScreenHeight))
    {
        XLOG_ERROR("Renderer init failed; exiting");
        return 1;
    }

    input::Init();

    char videoInfo[96];
    _snprintf(videoInfo, sizeof(videoInfo) - 1, "%uX%u %s",
              (unsigned int)videoMode.dwDisplayWidth,
              (unsigned int)videoMode.dwDisplayHeight,
              videoMode.fIsWideScreen ? "16:9" : "4:3");
    videoInfo[sizeof(videoInfo) - 1] = '\0';

    ui::ScreenModel model;
    ui::CalibrationState calibration;
    ZeroMemory(&calibration, sizeof(calibration));

    net_job::Start();

    Screen screen = ScreenMain;
    unsigned int previousButtons = 0;

    XLOG_INFO("Entering render loop");
    const DWORD startTime = GetTickCount();

    bool running = true;
    while (running)
    {
        ui::InputSnapshot snapshot;
        ZeroMemory(&snapshot, sizeof(snapshot));

        bool exitRequested = false;
        input::Poll(snapshot, exitRequested);

        if (exitRequested)
        {
            running = false;
            break;
        }

        // Rising edges for the screen-level buttons.
        const unsigned int pressed = snapshot.buttons & ~previousButtons;
        previousButtons = snapshot.buttons;

        const DWORD now = GetTickCount();

        net_job::Snapshot job;
        net_job::Poll(job);

        if (screen == ScreenMain)
        {
            if ((pressed & ui::ButtonStart) != 0 &&
                (snapshot.buttons & ui::ButtonBack) == 0)
            {
                ui::CalibrationBegin(calibration, insets, kScreenWidth, kScreenHeight);
                screen = ScreenCalibration;

                XLOG_INFO("Calibration opened: L%d T%d R%d B%d",
                          calibration.insets.left, calibration.insets.top,
                          calibration.insets.right, calibration.insets.bottom);
            }
            else if ((pressed & ui::ButtonA) != 0 &&
                     job.stage == net_job::StageFailed)
            {
                net_job::Retry();
            }
        }
        else
        {
            const int previousEdge = calibration.selectedEdge;

            if ((pressed & ui::ButtonX) != 0)
            {
                ui::CalibrationToggleMode(calibration);
                XLOG_INFO("Calibration mode: %s",
                          ui::CalibrationModeName(calibration.mode));
            }

            if ((pressed & ui::ButtonY) != 0)
            {
                ui::CalibrationReset(calibration, kScreenWidth, kScreenHeight);
                XLOG_INFO("Calibration reset to defaults: L%d T%d R%d B%d",
                          calibration.insets.left, calibration.insets.top,
                          calibration.insets.right, calibration.insets.bottom);
            }

            ui::CalibrationUpdate(calibration, snapshot.buttons,
                                  (unsigned int)now,
                                  kScreenWidth, kScreenHeight);

            if (calibration.selectedEdge != previousEdge)
            {
                XLOG_INFO("Calibration edge: %s",
                          ui::EdgeName(calibration.selectedEdge));
            }

            if ((pressed & ui::ButtonA) != 0)
            {
                const settings_file::SaveReport save =
                    settings_file::Save(calibration.insets);

                // Apply the calibrated area either way: the user can still see
                // the layout they just adjusted, and the status line says
                // whether it will survive a restart.
                insets = calibration.insets;

                if (save.ok)
                {
                    SetStatus(status, sizeof(status), "SAVED SAFE AREA");
                    XLOG_INFO("Settings saved to %s: L%d T%d R%d B%d",
                              save.path,
                              insets.left, insets.top,
                              insets.right, insets.bottom);
                }
                else
                {
                    SetStatus(status, sizeof(status), "SAVE FAILED: %s", save.detail);
                    XLOG_ERROR("Settings save failed (path='%s', detail='%s'); "
                               "using L%d T%d R%d B%d for this session only",
                               save.path[0] != '\0' ? save.path : "(none)",
                               save.detail,
                               insets.left, insets.top,
                               insets.right, insets.bottom);
                }

                screen = ScreenMain;
            }
            else if ((pressed & ui::ButtonB) != 0)
            {
                ui::CalibrationCancel(calibration);
                SetStatus(status, sizeof(status), "CANCELLED - NOT SAVED");

                XLOG_INFO("Calibration cancelled; keeping L%d T%d R%d B%d",
                          insets.left, insets.top, insets.right, insets.bottom);
                screen = ScreenMain;
            }

            if (screen == ScreenCalibration)
            {
                ui::BuildCalibrationScreen(calibration, snapshot,
                                           kScreenWidth, kScreenHeight,
                                           status, model);
            }
        }

        if (screen == ScreenMain)
        {
            ui::LibraryView view;
            ZeroMemory(&view, sizeof(view));
            view.stage = MapStage(job.stage);
            view.detail = job.detail;
            view.server = job.server;
            view.userName = job.userName;
            view.libraryNames = (job.stage == net_job::StageReady)
                                    ? job.libraryNames : NULL;
            view.libraryCount = (job.stage == net_job::StageReady)
                                    ? job.libraryCount : 0;
            view.librariesTruncated = job.librariesTruncated;
            view.elapsedMs = job.lastAttemptMs;
            view.settingsStatus = status;

            ui::BuildLibraryScreen(snapshot, insets, kBuildConfig, videoInfo,
                                   kScreenWidth, kScreenHeight, view, model);
        }

        renderer::Render(model);
    }

    // Stop the worker before tearing anything down: Abort() unblocks recv and
    // the wait below guarantees no thread touches the log or sockets after
    // the renderer is gone.
    net_job::Stop();

    XLOG_INFO("Leaving render loop after %u ms",
              (unsigned int)(GetTickCount() - startTime));

    renderer::Shutdown();
    XLOG_INFO("Exiting cleanly");

    // Flush the ring buffer on the way out so a late-attached debugger still
    // sees the whole session, one OutputDebugStringA call per line.
    xlog::Dump();

    return 0;
}
