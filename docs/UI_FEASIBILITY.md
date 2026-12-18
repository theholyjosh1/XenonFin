# UI feasibility (research only, M0 later-stage questions)

Evidence from the installed XDK (`C:\Program Files (x86)\Microsoft Xbox 360 SDK`)
and read-only public sources. No implementation is included. Jellyfin server
facts were verified against public master commit
`51a3e2d462f9417ab9302b07e220b3eceb503143` (2026-11-26), because there is no
Jellyfin server source in `third_party/reference/`.

## 1. System notifications ("miniblade")

Documented family in `include\xbox\xam.h`:
- `XNotifyCreateListener(ULONGLONG qwAreas)` `:736-740` — waitable handle;
  closed with `XCloseHandle`. First listener receives saved
  `XN_LIVE_INVITE_ACCEPTED`, `XN_SYS_UI`, `XN_SYS_SIGNINCHANGED`.
- `XNotifyGetNext(HANDLE, DWORD dwMsgFilter, PDWORD pdwId, PULONG_PTR pParam)`
  `:743-750`; filter 0 = any, only the latest notification per ID is stored.
- `XNotifyPositionUI(DWORD)` `:774-778`; positions at `:755-772`
  (`XNOTIFYUI_POS_TOPLEFT` … `BOTTOMRIGHT`, plus edges/centres).
- `XNotifyDelayUI(ULONG ms)` `:780-784`; max 120 s, 0 cancels.
- IDs/areas: `:605-642`; system IDs `:660-681`; custom IDs `:712-715`.
No signed-in profile is required by these four APIs. **None accepts text,
icon or sound** — custom messages are not possible through the documented
family. Sample listener use: `Source\Samples\System\GuideExtensibility\
GuideExtensibility.cpp:110,308`; `Source\Samples\Common\AtgSignIn.cpp:57,138`.

`XNotifyQueueUI` is **not declared** in headers and has no CHM topic; the
symbol exists only as an import from `xam.xex` in `lib\xbox\xav.lib`. Public
homebrew sources give ordinal 656 and signature
`VOID(int type, DWORD userIndex, ULONGLONG position, PWCHAR text, PVOID ctx)`
(`XeUnshackle/Utils.cpp:390-402`, commit `1bd85d2`) and Xenia confirms the
parameter layout (`xenia_canary/src/xenia/kernel/xam/xam_ui.cc:421-444`), but
the type/icon/sound constants are unverified. **Do not use it** until a
hardware probe verifies it; use the documented family for state only.

## 2. On-screen keyboard

`XShowKeyboardUI(DWORD dwUserIndex, DWORD dwFlags, LPCWSTR defaultText,
LPCWSTR title, LPCWSTR description, LPWSTR result, DWORD cchResult,
PXOVERLAPPED)` — `include\xbox\xbox.h:2362-2374`. Returns `ERROR_IO_PENDING`
(`winerror.h:1853`); completion via `XHasOverlappedIoCompleted`/
`XGetOverlappedResult` (`xbox.h:966-976`); check
`XOVERLAPPED.dwExtendedError` for `ERROR_CANCELLED` vs `ERROR_SUCCESS`.
Input buffers must stay valid until completion (no stack buffers). Flags in
`xam.h:467-494` include `VKBD_DEFAULT`, `VKBD_LATIN_FULL`, `VKBD_PASSWORD`,
`VKBD_NUMERIC`, `VKBD_SELECT_OK`, `VKBD_HIGHLIGHT_TEXT`. Samples:
`Source\Samples\Online\StringVerify\StringVerify.cpp:133-168,230-248` (sign-in
check, zeroed `XOVERLAPPED`, pending completion),
`Source\Samples\ui\XuiTabbedScene\XuiTabbedScene.cpp:661-694` (`XUSER_INDEX_ANY`,
disable scene input while open). `XUSER_INDEX_ANY = 0xFF` at
`xinputdefs.h:25`. Good for search or Quick Connect codes later, but Jellyfin
Quick Connect itself was not found in the local client references; it would
need a server-source check and a new REST call.

## 3. Jellyfin → console notifications over the websocket

No websocket client exists in the local references (grep found none), and
Jellyfin server source is not local; facts below are from the public server
source at the commit named above.
- Route: any websocket upgrade request is accepted by
  `Jellyfin.Api/Middleware/WebSocketHandlerMiddleware.cs:29-38`; `/socket` is
  the conventional client path but not hard-coded (`WebSocketTests.cs:24-29`).
- Auth: `Emby.Server.Implementations/HttpServer/WebSocketManager.cs:38-55`
  authenticates the request; token via `Authorization: MediaBrowser ...`
  (`AuthorizationContext.cs:229-268`, keys `:84-89`) or query `ApiKey`
  (`:103-106`). Reuse the header built in
  `third_party/reference/jellyfin360/src/JellyfinApi.cpp:241-252`.
- Capabilities: `POST /Sessions/Capabilities` (`SessionController.cs:341-375`)
  with `SupportedCommands` including `DisplayMessage` (`GeneralCommandType.cs:38`);
  full DTO at `ClientCapabilitiesDto.cs:13-40`.
- Keep-alive: server loses a socket after 60 s and forces keep-alive after
  45 s (`SessionWebSocketListener.cs:24-36,269-278`); client should answer
  `{"MessageType":"KeepAlive"}` and send one at <=30 s
  (`ForceKeepAliveMessage.cs:7-9`).
- DisplayMessage wire form: `{"MessageId":"…","MessageType":"GeneralCommand",
  "Data":{"Name":"DisplayMessage","ControllingUserId":"…","Arguments":
  {"Header":"…","Text":"…","TimeoutMs":"5000"}}}` built in
  `SessionManager.cs:1289-1307`, envelope fields in `WebSocketMessage.cs:9-21`,
  `GeneralCommand.cs:22-26`; REST trigger at `SessionController.cs:270-297`.
- Minimal RFC 6455 client: GET with `Upgrade: websocket`,
  `Sec-WebSocket-Key` (base64 of 16 random bytes), `Sec-WebSocket-Version: 13`
  (RFC 6455 `:933-966`); validate 101 + `Sec-WebSocket-Accept`
  (`:373-408`); client frames must be masked with a 4-byte key (`:1575-1618`);
  opcodes text 0x1, close 0x8, ping 0x9, pong 0xA (`:1581-1595`). No extension
  or subprotocol is required by the server. On the 360
  `winsockx.h:1002,1060` define `htons/ntohl` as identity, but build frame
  headers byte-by-byte and never treat a little-endian integer as a length.
- Reusable local pieces: `jellyfin360/src/Http.cpp:85-106` (DNS cache),
  `:109-172` (socket with `SO_XBOX_INSECURE`, timeouts, pipe), `:175-209`
  (URL parse/escape); SHA-1/base64 in its bundled mbedTLS
  (`external/mbedtls/include/mbedtls/sha1.h:319`, `base64.h:88`,
  licence Apache-2.0 OR GPL-2.0-or-later at `external/mbedtls/LICENSE:1-4`).
  A small RFC 6455 shim still has to be written. Start with plain `ws://`.

## 4. Other NXE-style UI items

- Images: `D3DXCreateTextureFromFileInMemory` and `D3DXIFF_JPG/PNG` are
  documented (`include\xbox\d3dx9tex.h:1514-1519,179-192`); XUI helpers at
  `xuirender.h:466-470`. Our FFmpeg has PNG/zlib disabled
  (`docs/THIRD_PARTY.md:24-30`), so use D3DX/XUI or deliberately re-enable.
- Fonts: XDK FontMaker (`.tga` + `.abc`) in the CHM; a proven bitmap-atlas
  reader/uploader is `jellyfin360/src/Font.cpp:59-64,123-190` with 4:3 squeeze
  at `:70-73`. Our current font is `src/ui/font5x7.cpp`.
- Textures/shaders: `jellyfin360/src/FFPlayer.cpp:23-49,1063-1079`;
  3 rotated textures to avoid GPU stalls.
- Safe area: XDK requires critical UI inside title-safe (CHM
  `xuitool_safe_areas.htm`); reference uses a 10% inset at 1280x720
  (`jellyfin360/src/App.cpp:10-22,49-53`). We already have portable integer
  safe-area math (`src/ui/safe_rect.cpp:35-77`) and a calibration screen.
- Input: `XInputGetState` (`xbox.h:230-241`), keystrokes (`:307-319`),
  `XUSER_INDEX_ANY` (`xinputdefs.h:25`). Use `XN_SYS_UI` to suppress our input
  while Guide/keyboard is open.

## Tiny test plan for later (unattended, <=1 Hz logging, `[RESULT]`, hard timeout)
1. PC unit tests for RFC 6455 masking and `Sec-WebSocket-Accept` against the
   RFC sample; parse a captured DisplayMessage JSON envelope.
2. PC integration: fake client connects `ws://host/socket`, posts capabilities,
   triggers `/Sessions/{id}/Message`, checks envelope and keep-alive reply.
3. 360 keyboard probe with static buffers and `VKBD_LATIN_PASSWORD`; log
   `ERROR_IO_PENDING`, completion error, cancel path, and no-profile behaviour.
4. 360 notification probe: `XNotifyCreateListener(XNOTIFY_SYSTEM|XNOTIFY_CUSTOM)`,
   log `XN_SYS_UI` transitions; separately feature-flag ordinal 656 and never
   ship it until verified.
5. Visual: safe-area overlay + poster at 1280x720 on 16:9 and 4:3.
6. Every probe exits by itself, writes `[RESULT]`, and logs at most once/second.
