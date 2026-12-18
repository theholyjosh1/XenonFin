// nxe_ui.h - XenonFin's NXE-style shell (UI build only): home carousel,
// series/season/folder lists, details screen and the playback bar.
// Design units are 640x480 (gfx transform maps them to the backbuffer).
// All server work runs on a worker thread; the render thread only uploads.
#pragma once
#include <xtl.h>
#include <string>
#include <vector>
#include <functional>
#include "JellyfinApi.h"
#include "Tasks.h"
#include "xf_font.h"
#include "poster_cache.h"
#include "server_socket.h"

namespace nxe
{
    // User options (Options row). Saved by the app in game:\xenonfin.ini.
    struct Settings
    {
        int quality;     // stream preset 0..3 (app kPresetKbps/kPresetHeight)
        int display;     // 16:9 on 4:3: 0 letterbox, 1 stretch, 2 zoom
        int stats;       // playback stats line 0/1
        int subtitles;   // 0 off, 1 server default
        int safe[4];     // screen edges: left, top, right, bottom insets (640x480 px)
        int liveTv;      // Library Options: Live TV row (0 = off, the default)
        int music;       // Library Options: Music row (0 = off, the default)
    };

    // Implemented by the app.
    struct Host
    {
        // fromSeconds > 0: start there; 0: from the beginning (no prompt).
        virtual void PlayItem(const Jellyfin::Item& item, double fromSeconds, int audioIndex = -1,
                              int subtitleIndex = -1) = 0;   // stream indexes, -1 = server default, -2 = subtitles off
        // Apply and save changed options.
        virtual void ApplySettings(const Settings& s) = 0;
        // Sign in again with the saved account; returns the new client or NULL.
        virtual Jellyfin::Client* SignIn() = 0;
        virtual std::wstring UserName() = 0;
        // Login page (U9): sign in with a typed account or a Quick Connect
        // token; on success the app saves the sign-in and returns its client.
        virtual Jellyfin::Client* LoginPassword(const std::string& server, const std::wstring& user,
                                                const std::wstring& password, std::string& error) = 0;
        virtual Jellyfin::Client* LoginToken(const std::string& server, const std::string& token,
                                             const std::string& userId, const std::wstring& userName,
                                             std::string& error) = 0;
        virtual void ForgetSignIn() = 0;          // after Sign Out: the saved token is dead
        virtual bool HasSavedPassword() = 0;      // jellyfin.ini holds a password (A signs in again)
        virtual std::string ServerUrl() = 0;      // current server, "" before the first sign-in
        virtual std::string DeviceId() = 0;       // this console's Jellyfin DeviceId
        // Playback controls bar (A6): see PlayerCmd.
        virtual void PlayerCommand(int cmd, int a = 0, int b = 0) = 0;
        // Jellyfin dashboard Playstate command (Stop, Pause, Unpause, PlayPause, ...).
        virtual void RemoteCommand(const std::string& command) = 0;
        virtual ~Host() {}
    };

    // A6 controls: pause/resume; stop (back to the menu); add a seconds to the
    // pending seek; restart here with audio stream a / subtitle stream b;
    // toggle the playback info line.
    enum PlayerCmd { CMD_PAUSE, CMD_STOP, CMD_SEEK, CMD_TRACKS, CMD_INFO, CMD_VOLUME };   // CMD_VOLUME a = 0..100

    struct PlayState
    {
        double position, duration;
        bool paused, loading;
        int pendingSeek;   // accumulated D-pad seek in seconds (0 = none)
    };

    // Outside the class: VS2010 lambdas cannot name nested types.
    enum RowKind { ROW_RESUME, ROW_NEXTUP, ROW_LATEST, ROW_LIBRARY, ROW_OPTIONS, ROW_LIVETV, ROW_MUSIC };

    struct Row
    {
        RowKind kind;
        std::wstring name;
        std::string path;           // listing path
        std::vector<Jellyfin::Item> items;
        int total, focus;
        bool loading, loaded, failed;
        float scrollFrom, scrollTo; DWORD scrollStart;
        DWORD bounceStart; int bounceDir;
    };
    struct List
    {
        Jellyfin::Item parent;
        std::wstring title, header;
        std::vector<Jellyfin::Item> items;
        int total, focus, top;
        bool loading, failed;
        float viewFrom, viewTo; DWORD viewStart;
        int gen;
    };
    struct Track { std::wstring text; bool isDefault; int index; };   // index = MediaStream Index
    struct Details
    {
        Jellyfin::Item item;
        bool loading, loaded;
        std::vector<Track> audio, subs;
        std::wstring video;          // "1920x1080 H264 SDR 8.2 Mbps 23.976 fps"
        std::vector<std::wstring> overview;
        int scroll, button;
        int audioSel, subSel;          // chosen tracks (subSel -1 = off)
        bool tracksTouched;            // false: let the server / Options decide
        int gen;
    };
    enum Screen { HOME, LIST, DETAILS, OPTIONS, ABOUT, CALIBRATE, SIGNED_OUT, LOGIN };

    class Shell
    {
    public:
        Shell();
        ~Shell();

        // fontPath: game:\convection.xfp or game:\lato.xfp.
        bool Startup(const char* fontPath, const char* fallbackFont);
        void Connect(Jellyfin::Client* api, Host* host);
        // First run or failed sign-in: the login page (server, then account or
        // Quick Connect). server may be "" (then discovery runs).
        void StartLogin(Host* host, const std::string& server, const std::string& message);
        bool LoginActive() const { return m_screen == LOGIN; }
        // The server rejected the token (HTTP 401): drop the session state as
        // Sign Out does (no server logout, the token is already dead) and open
        // the login page with message.
        void SessionExpired(const std::string& message);
        // Xbox system pop-up (XNotify) with text, e.g. a playback error.
        bool Notify(const std::wstring& text) { return QueueNotification(text); }
        // Screen mapping of the 640x480 design (full screen) and the options.
        void SetScreen(float ox, float oy, float scale);
        void SetSettings(const Settings& s);
        bool Ready() const { return m_fonts.Ready(); }

        void Update(WORD pressed, WORD held, DWORD now);   // menu input + loading
        void Render(DWORD now);                             // the menu layer
        void Pump(DWORD now);                               // every frame, also in playback

        // Playback bar (drawn over the video when active).
        void BarPoke(DWORD now) { m_barPoke = now; m_barDismissed = false; }
        // Grey NXE box in the top-right corner (display mode), ~2 s.
        void ShowOsd(const std::wstring& text, DWORD now) { m_osdText = text; m_osdKind = 0; m_osdTick = now; }
        void RenderPlaybackBar(const PlayState& st, DWORD now);
        // During playback: Start opens the controls row of the bar (it then
        // takes every press), Up/Down change the volume, B hides a visible bar
        // before it stops. Returns true when the app must ignore the press.
        bool PlaybackInput(WORD pressed, WORD held, DWORD now);
        // Media remote: Info (details of the focused item), Title (home),
        // Info during playback (playback info line).
        void RemoteInfo();
        void RemoteHome();
        void TogglePlayInfo();
        void OnPlaybackEnded();
        void SetPlaying(bool playing) { m_playing = playing; m_images.SetPaused(playing && !m_music); }
        // Live TV (no pause or seeking) and music (Now Playing screen, queue).
        bool LiveActive() const { return m_live; }
        bool MusicActive() const { return m_music; }
        void RenderMusic(const PlayState& st, DWORD now);
        bool MusicNext(int dir);           // play the next / previous queue entry; false at the ends

        // Small helpers shared with the app's own screens (resume prompt...).
        xf::Fonts& Fonts() { return m_fonts; }
        void DrawBackground();
        float DrawLegend(bool a, bool b, bool y, const wchar_t* aText = L"Select",
                        const wchar_t* yText = L"Play", bool x = false, const wchar_t* xText = 0);

    private:


        // Loading.
        void LoadHome();
        void LoadRow(int index, int start);
        void ReloadHomeCategories();
        void OpenList(Jellyfin::Item parent);
        void LoadListPage(int start);
        void OpenDetails(const Jellyfin::Item& item);
        void Activate(const Jellyfin::Item& item);
        // Menu change: the current screen fades out (120 ms), then the action
        // runs and the new screen fades in (150 ms), like the home row switch.
        void Transition(const std::function<void()>& action, DWORD now);
        float TransitionAlpha(DWORD now) const;
        bool TransitionBusy() const { return m_transPending; }
        void Play(const Jellyfin::Item& item, double from, int audioIndex = -1, int subtitleIndex = -1);
        void PlayDetails(double from);   // with the tracks chosen on the details screen
        std::wstring TrackValue(bool audio) const;

        // Input per screen.
        void HomeInput(WORD pressed, WORD rep, DWORD now);
        void ListInput(WORD pressed, WORD rep, DWORD now);
        void DetailsInput(WORD pressed, WORD rep, DWORD now);

        // Drawing.
        void DrawHome(DWORD now);
        void DrawList(DWORD now);
        void DrawDetails(DWORD now);
        void DrawPoster(const Jellyfin::Item& it, bool progress, float x, float yCenter,
                        float w, float h, float alpha, float bright);
        void DrawSphere(DWORD now);
        void DrawTopRight(const wchar_t* left, const wchar_t* right);
        void DrawButton(int which, float x, float y, float d, float alpha = 1);
        void DrawPanel(float x, float y, float w, float h, float alpha);
        void DrawSelection(float x, float y, float w, float h);
        void DrawMarquee(const std::wstring& text, float x, float y, float size,
                         xf::Weight w, DWORD color, float width, DWORD since, DWORD now,
                         DWORD shadow = 0);
        void DrawBackdrop(const std::string& art, DWORD now);
        float DrawSymbolHint(float px, const wchar_t* glyphs, const wchar_t* text);
        // Options, About, screen-edge calibration, sign out.
        void OpenOptions(const std::string& which);
        void OptionsInput(WORD pressed, WORD rep, DWORD now);
        void AboutInput(WORD pressed);
        void CalibrateInput(WORD pressed, WORD held, DWORD now);
        void ConfirmInput(WORD pressed, WORD rep);
        void SignedOutInput(WORD pressed);
        void DrawOptions(DWORD now);
        void DrawAbout(DWORD now);
        void DrawCalibrate(DWORD now);
        void DrawConfirm();
        void DrawSignedOut(DWORD now);
        void DrawOptionTile(const std::string& id, const std::wstring& title, const std::wstring& sub,
                            float x, float y, float w, float h, float alpha, float bright, bool reflect = true);
        void DrawOptionIcon(const std::string& id, float cx, float cy, float s, float alpha, float bright);
        int OptionCount() const;
        std::wstring OptionName(int row) const;
        std::wstring OptionValue(int row) const;
        std::wstring OptionHelp(int row) const;
        void ChangeOption(int row, int dir);
        // Safe area: content is drawn into the user's visible screen area,
        // backgrounds and the playback bar fill the whole screen.
        void UpdateSafe();
        void UseFull();
        void UseSafe();
        float FullY(float safeY) const;
        // Screens drawn over the light NXE floor use dark legend text.
        bool OnFloor() const
        { return m_screen == HOME || m_screen == OPTIONS || m_screen == ABOUT || m_screen == SIGNED_OUT; }
        std::wstring InfoLine(const Jellyfin::Item& it, int index, int total) const;
        static std::string PosterPath(const Jellyfin::Item& it);
        static std::wstring Duration(int ms);

        WORD Repeat(WORD held, DWORD now);

        xf::Fonts m_fonts;
        xf::PosterCache m_images;
        TaskQueue m_tasks;
        Jellyfin::Client* m_api;
        Host* m_host;
        IDirect3DTexture9* m_buttons[4];   // A B X Y (private SDK images), may be NULL
        IDirect3DTexture9* m_sphere;       // optional private image

        Screen m_screen;
        std::vector<Row> m_rows;
        int m_row, m_prevRow;
        float m_stackFrom, m_stackTo; DWORD m_stackStart, m_rowChange;
        bool m_homeLoading, m_homeLoaded;
        std::string m_homeError;
        std::vector<List> m_lists;        // navigation stack of LIST screens
        Details m_details;
        bool m_detailsFromList;
        int m_gen;
        DWORD m_focusSince;               // for the marquee
        WORD m_repDir; DWORD m_repStart, m_repLast;
        int m_marqueeRepeats;
        Jellyfin::Item m_nowPlaying;
        DWORD m_barPoke;
        float m_barAlpha; DWORD m_barTick;
        DWORD m_frameTick, m_frameMax, m_frameSum; int m_frames;
        bool m_playing;
        xf::Fonts m_symbols;               // XDK Convection Symbol (private), optional
        Settings m_settings;
        float m_fx, m_fy, m_fs;            // full-screen mapping
        float m_sx, m_sy, m_ss;            // safe-area mapping
        std::string m_optPage;             // "video" or "audio"
        int m_optFocus;
        bool m_confirm; int m_confirmFocus;
        bool m_signingOut;
        // Library Options (Live TV, Music) and the rows they add.
        std::vector<Jellyfin::Item> m_sections;   // the server's libraries, in its order
        bool m_liveTvAvailable, m_musicAvailable;
        void BuildRows(const std::vector<Row>& old);
        static void InitRow(Row& r);
        void DrawChannelCard(const Jellyfin::Item& it, float x, float y, float w, float h, float alpha, float bright);
        void DrawFit(IDirect3DTexture9* tex, float x, float y, float w, float h, DWORD tint);
        // Music: lists, queue and the Now Playing screen.
        std::vector<Jellyfin::Item> m_queue;
        int m_queuePos;
        bool m_music, m_live;
        int m_musFocus;                    // Now Playing controls: 0 play/pause, 1 previous, 2 stop, 3 next, 4 volume
        DWORD m_trackSince;                // marquee start for the playing track
        void OpenMusic(const std::string& which);
        void PlayQueue(const std::vector<Jellyfin::Item>& queue, int start);
        void PlayList(const Jellyfin::Item& parent, int start);   // an album (or any list) from entry start
        bool MusicInput(WORD pressed, WORD held, DWORD now);
        static bool IsMusicList(const List& l);
        static std::string MusicArt(const Jellyfin::Item& it);
        std::wstring m_serverInfo;         // About: name + version (Ping)
        void* m_calib;                     // ui::CalibrationState while calibrating
        std::function<void()> m_transAction;
        bool m_transPending;
        DWORD m_transStart, m_transIn;
        std::string m_lastBackdrop, m_prevBackdrop;   // crossfade between backdrops
        HANDLE m_notify;                   // XNotifyCreateListener (system area), logged
        xf::ServerSocket m_socket;         // dashboard messages (Send message) -> XNotify
        DWORD m_wsCheckTick;               // one GET /Sessions after connecting (log only)
        void StartRemoteMessages();
        bool QueueNotification(const std::wstring& text);
        // System keyboard (U9): m_kb = field being typed (KB_*), 0 idle.
        int m_kb;
        XOVERLAPPED m_kbOv;
        wchar_t m_kbText[256];
        DWORD m_kbRetryUntil;              // a keyboard still closing refuses to open: retry
        int m_kbPending;                   // field waiting for that retry
        void ShowKeyboard(int field);
        void PollKeyboard();
        // Login page.
        int m_loginStep;                   // 0 server, 1 account, 2 Quick Connect
        int m_loginFocus;
        std::string m_loginServer;         // normalised URL being used
        std::wstring m_loginServerName, m_loginServerVersion;
        bool m_loginQc;                    // Quick Connect enabled on that server
        std::wstring m_loginUser, m_loginPass;
        std::wstring m_loginMsg;           // status or error under the panel
        bool m_loginBusy;
        int m_loginAction;                 // deferred sign-in: 1 password (runs next frame)
        bool m_loginSearching;
        std::vector<std::pair<std::wstring, std::string> > m_loginFound;   // name, address
        std::string m_qcCode, m_qcSecret;
        DWORD m_qcPollTick;
        bool m_qcPolling;
        int m_loginGen;
        void LoginInput(WORD pressed, WORD rep, DWORD now);
        void DrawLogin(DWORD now);
        void DiscoverServers();
        void CheckServer(const std::string& typed);
        void StartQuickConnect();
        void PollQuickConnect(DWORD now);
        void LoginDone(Jellyfin::Client* api, const std::string& error);
        // Playback controls (A6) and what they need about the playing item.
        bool m_ctrlOpen;
        int m_ctrlFocus;
        DWORD m_ctrlPoke;
        bool m_playInfo;
        bool m_barDismissed;               // B hid the bar; the next B stops
        int m_volume;                      // 0..100, default 100 (as decoded)
        bool m_muted;
        int m_volDir;                      // volume key sequence: direction, start, last step
        DWORD m_volStart, m_volLast, m_volRep, m_volLogTick;
        int m_volLogged;
        std::wstring m_osdText;
        int m_osdKind;                     // 0 text, 1 volume
        DWORD m_osdTick;
        void ChangeVolume(int delta, DWORD now);
        void DrawOsd(DWORD now);
        std::vector<Track> m_pAudio, m_pSubs;
        int m_pAudioSel, m_pSubSel;        // m_pSubSel -1 = off
        std::vector<Jellyfin::Item> m_pEpisodes;   // the season of the playing episode
        int m_pGen;
        int EpisodeOffset(int dir) const;  // index of the previous/next episode or -1
        bool ControlEnabled(int b) const;
        std::wstring ControlLabel(int b, bool paused) const;
        void ActivateControl(int b, DWORD now);
        void DrawControlIcon(int b, float cx, float cy, DWORD c, DWORD hole, bool paused);
        void LoadPlayContext(const Jellyfin::Item& item, int audioIndex, int subtitleIndex);
    };
}
