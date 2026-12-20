# Razer Chroma shim - 1:1 fidelity checklist and gap report

Audit of `integrations/game_wrappers/razer/chroma_shim/` (`RzChromaSDK64.dll` / `RzChromaSDK.dll`) against the real
Razer Chroma SDK. **Report only** - no shim/plugin source was changed, nothing was built.
Date of audit: 2026-12-16. Shim file audited: `chroma_shim.cpp` (1076 lines). Scratch downloads lived in
`%TEMP%\fidelity_razer` (nothing vendor-owned is in the repo).

Status legend: **MATCH** = behaves like the real SDK for what games can observe; **PARTIAL** = works but loses
information or is lenient; **MISSING** = not implemented; **DIFFERENT** = implemented but behaves/layouts differently
(likely bug); **UNKNOWN** = no primary source or no way to verify without a real Synapse/game run.

## Source key

| Tag | Source |
|---|---|
| `[T]` | `razerofficial/CChromaEditor` @ 6ce8b24, `CChromaEditorLibrary/RzChromaSDKTypes.h` (official structs/enums; line numbers cited) |
| `[D]` | same repo, `RzChromaSDKDefines.h` (device GUIDs) |
| `[L]` | same repo, `CChromaEditorLibrary/RzChromaSDK.cpp` (how Razer's own wrapper loads/validates the DLL) |
| `[CP]` | same repo, `ChromaSDKPlugin.cpp` (how Razer's plugin calls `Create*Effect`) |
| `[E]` | `razerofficial/CSDK_ChromaGameSample` @ 29387bd `Razer/RzErrors.h` (return codes) |
| `[GS]` | same repo `README.md` (RzChromatic, priority list L515) |
| `[W]` | https://doc.wyvrn.com/docs/chroma-sdk/ (Razer's docs moved to Wyvrn; C++ / Unity pages) |
| `[R]` | https://assets.razerzone.com/dev_portal/REST/html/index.html (+ per-device pages) - REST API docs |
| `[C]` | `CoraleStudios/Colore` @ db4fdf0 (`NativeApi.cs`, `NativeSdkMethods.cs`, `RegistryHelper.cs`) - what Colore-based Unity/.NET games do |
| `[A]` | `Aurora-Wrappers` @ 1c121a1 `Project-Aurora/Aurora-RazerLEDWrapper/dllmain.cpp` (community emulator, prior art) |
| `[RE]` | `MartB/RETC` @ 27a64e9 `shim.cpp`, `commonData.h` (community emulator, prior art) |
| `[CAT]` | Razer Chroma Workshop `games.json` (list of Chroma-supporting titles) |
| shim | `cs` = `chroma_shim/chroma_shim.cpp`; `cm` = `chroma_shim/CMakeLists.txt`; `def` = `chroma_shim.def`; `gu` = `common/gw_udp_emit.cpp`; `gc` = `common/gw_sdk_client.cpp`; `inst` = `razer/install_chroma_shim.ps1`; `all` = `razer/install_chroma_shim_all.ps1` |

---

## A. DLL names, loading, registry, installation

| ID | Item | Official behaviour (source) | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| A01 | Legacy 64-bit DLL name `RzChromaSDK64.dll` | Colore / older Unity & native games `LoadLibrary("RzChromaSDK64.dll")` `[C NativeSdkMethods.cs:69-70, RegistryHelper.cs:162]`; CChromaEditor before 2024-04-18 too `[L:12-14 history, commit 47855ed]` | `OUTPUT_NAME RzChromaSDK64` `cm:15`, installed beside exe `inst` | MATCH | Cat Quest II / Cat Quest (Colore, per `razer/README.md:38`); confirm capture log appears |
| A02 | Legacy 32-bit DLL name `RzChromaSDK.dll` | same sources | `OUTPUT_NAME RzChromaSDK` `cm:17`, x86 build | MATCH | Cat Quest II (x86) |
| A03 | **Modern DLL name `RzChromatic64.dll` / `RzChromatic.dll`** | Razer's current wrapper loads `RzChromatic64.dll` / `RzChromatic.dll` `[L:12-14, 412-416]`; sample README `[GS README.md:91, 118]` | Not built or installed; `Documentation/GAME_WRAPPERS.md:45` claims CChromaEditorLibrary/UnityNative "loads `RzChromaSDK*.dll`" - true only for pre-Apr-2024 builds | MISSING | Any Unity/Unreal title shipping `CChromaEditorLibrary64.dll` built after Apr 2024: `strings` the DLL for `RzChromatic` |
| A04 | Wrapper validates **all 17 exports** before accepting the DLL; one missing -> `RZRESULT_FAILED`, `FreeLibrary` | `[L:30-47 export list, 427-444 validation]` | 15 exports (`def`); lacks `IsActive`, `IsConnected`, `SetEventName` | MISSING | `dumpbin /exports RzChromaSDK64.dll` vs `[L:30-47]` |
| A05 | DLL file version >= 1.0.0.36 on RzChromatic | `[L:392-396]` -> otherwise `RZRESULT_DLL_NOT_FOUND` (6023) | `cm` has no `.rc` / VERSIONINFO | MISSING | Properties -> Details of the built DLL |
| A06 | Optional Authenticode check (issuer "Razer USA Ltd.") when game built with `CHECK_CHROMA_LIBRARY_SIGNATURE`; fail -> `RZRESULT_DLL_INVALID_SIGNATURE` (6033) | `[L:317-325, 398-408]`, `[GS README.md:91-93]` | Unsigned | UNKNOWN | Depends on how each game compiled the wrapper; try shim in Razer's `CSDK_ChromaGameSample` to see |
| A07 | DLL search order for RzChromatic: app dir, System32, Windows, PATH | `[L:326-380]` -> app-dir drop-in is honoured first | `inst` copies next to the game exe | MATCH | Install, run game, see `%TEMP%\openrgb_gw_capture_*.log` |
| A08 | Legacy `RazerChromaSDK(64).dll` name | Only mentioned by our own scripts; no primary source retrieved | `inst:94`, `all:73-74` overwrite if present | UNKNOWN | `strings` the game exe/wrapper for the name |
| A09 | Registry gate `HKLM\SOFTWARE\WOW6432Node\Razer Chroma SDK\Enable` (DWORD 1); 32-bit processes see it via redirection as `SOFTWARE\Razer Chroma SDK`; fallback `...\Apps\Enable` | `[C RegistryHelper.cs:100-110, 146-151, 185-221]` | `inst:100-115` writes `Enable=1` (admin) | MATCH | Colore title refuses to init without it |
| A10 | `MajorVersion` / `MinorVersion` / `RevisionNumber` values Colore reads for SDK version logging | `[C RegistryHelper.cs:185-221]` (reads only; no minimum documented) | `inst:113-115` writes 1 / 10 / 6 (arbitrary) | UNKNOWN | Not gated by anything we found |
| A11 | HKCU `Razer\ChromaSDK` / per-user keys | No primary source found describing HKCU keys | none | UNKNOWN | `procmon` of a real Synapse + game, outside this audit |
| A12 | Real Synapse DLL location (System32 / SysWOW64) | Community knowledge; `[RE README]` warns against a global drop-in | per-game local copy by design | MATCH | by design |
| A13 | cdecl, undecorated exports, both bitnesses | `[C NativeSdkMethods.cs:49 Cdecl]`; `dumpbin` of our x64 and x86 builds shows plain names | `def`, x64 + x86 builds | MATCH | `dumpbin /exports` |
| A14 | `install_chroma_shim_all.ps1` treats `CChromaEditorLibrary*` / `UnityNativeChromaSDK*` as "Chroma games" | those libraries now load `RzChromatic*` (see A03) so dropping `RzChromaSDK*` next to them is a no-op | `all:67-70` | DIFFERENT | Install into a post-2024 Unity title; no capture log appears |

## B. API functions / exports

| ID | Item | Official behaviour (source) | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| B01 | `Init()` | Returns `RZRESULT_SUCCESS`, or `RZRESULT_SERVICE_NOT_ACTIVE` (1062) when Synapse missing `[E]`; double init -> `RZRESULT_ALREADY_INITIALIZED` (1247) per `[E]` / `[A:1761]` | `cs:603-609` always SUCCESS, never fails, never "already" | PARTIAL | Call `Init` twice from a test harness |
| B02 | `InitSDK(APPINFOTYPE*)` | Modern entry; struct = `wchar_t Title[256]`, `wchar_t Description[1024]`, `Author{wchar_t Name[256], Contact[256]}`, `DWORD SupportedDevice`, `DWORD Category` `[T:20-31]`; also `WM_CHROMA_EVENT = WM_APP+0x2000` `[T:18]` | `cs:38-45` uses `char[256]` x3 + `int` x2 (wrong sizes/charset); `cs:611-617` logs `info->Title` as narrow text | DIFFERENT | Log title of a Unity (wide-char) title: expect garbage/1 char |
| B03 | `UnInit()` | Releases session; lights return to Synapse profile `[W]` | `cs:619-632` clears effects, blocking `ClearDevices`, `EndSession` | MATCH | Quit game normally; devices release in plugin |
| B04 | `CreateEffect(RZDEVICEID, EFFECT_TYPE, PRZPARAM, RZEFFECTID*)` | Generic entry; see section D | `cs:714-758` | DIFFERENT | see D |
| B05 | `CreateKeyboardEffect` / `CreateMouseEffect` / `CreateHeadsetEffect` / `CreateMousepadEffect` / `CreateKeypadEffect` / `CreateChromaLinkEffect` | Per-device entry points `[L:30-47]`, `[CP:582-623]` | `cs:634`, `760`, `816`, `865`, `910`, `965` all exported | MATCH | `dumpbin /exports` |
| B06 | `pEffectId == NULL` -> apply immediately | `[A:1865-1878]`, `[RE]`, REST POST creates / PUT applies `[R]` | `cs:471-476` applies | MATCH | Cat Quest II custom frames |
| B07 | `pEffectId != NULL` -> **out** GUID (new each call), effect is applied only by `SetEffect(id)` and must be `DeleteEffect`ed | `[T]`, `[CP:1078, 1089]`, `[R]` ("create returns id; apply with PUT") | `cs:470-496` stores **and applies at create time** (`ApplyEffect` L494) | DIFFERENT | Game that pre-creates N effects then `SetEffect`s one: shim shows the last created, not the last set |
| B08 | New GUID per create | Real SDK generates it | `cs:478-488` reuses a non-null caller GUID, calls `CoCreateGuid` only for `GUID_NULL` | UNKNOWN | Official C++ doc pages returned 403 (see Not accessed); prior art `[A]` also reuses |
| B09 | `SetEffect(id)` | Applies stored effect; unknown id returns an error | `cs:1018-1042` applies; unknown id -> SUCCESS (L1037) | PARTIAL | Call with random GUID |
| B10 | `DeleteEffect(id)` | Frees the effect handle; **lights stay as set** until replaced | `cs:1002-1015` erase only, SUCCESS even if unknown | MATCH | any game; devices do not go dark |
| B11 | `QueryDevice(GUID, DEVICE_INFO_TYPE&)` | Fills `DeviceType` and `Connected`; absent device -> `RZRESULT_DEVICE_NOT_CONNECTED` (1167) `[T:47-64]`, handled by `[C NativeApi.cs:105-115]` | `cs:1062-1076` always `Connected=1`, SUCCESS for any GUID (unknown GUID -> Keyboard slot) | PARTIAL | Colore title enumerating devices; every class reports present |
| B12 | `DEVICE_INFO_TYPE.DeviceType` values 1 KB, 2 Mouse, 3 Headset, 4 Mousepad, 5 Keypad, 6 System, 7 Speakers, 8 ChromaLink, 255 All | `[T:47-64]` | `cs:559-577` maps ChromaLink -> **6 (System)** per our own table; speakers map to 3 | DIFFERENT | `QueryDevice(CHROMALINK_GUID)` should return 8 |
| B13 | `RegisterEventNotification(HWND)` | Synapse posts `WM_CHROMA_EVENT` on device add/remove `[T:18]`, `[W]` | `cs:1044-1048` no-op, never posts | PARTIAL | Harmless while `Connected` is always 1 |
| B14 | `UnregisterEventNotification()` | no args in current wrapper `[L]` | `cs:1050-1054` | MATCH | - |
| B15 | `IsActive(BOOL&)` | Whether this app currently owns Chroma focus `[L]`, `[GS README.md:515]` | not exported | MISSING | `dumpbin /exports` |
| B16 | `IsConnected(DEVICE_INFO_TYPE&)` | `[L]`, `[W]` | not exported | MISSING | same |
| B17 | `SetEventName(const wchar_t*)` | Chroma "event" haptics / Sensa path `[L]`, `[GS]` | not exported | MISSING | same |
| B18 | Calls before `Init` | Prior art returns `RZRESULT_INVALID` (-1) `[A]` / `NOT_VALID_STATE` (5023) `[RE]`; no primary doc | Create* return -1 (`cs:640` etc.); `SetEffect`/`QueryDevice`/`Delete` still succeed | PARTIAL | Harness: call `SetEffect` before `Init` |
| B19 | Null `pParam` for a non-NONE effect | `RZRESULT_INVALID_PARAMETER` (87) `[E]` (prior art `[RE]`) | Mouse/headset/etc. return SUCCESS silently (`cs:766-771`, `821-831`) | DIFFERENT | harness |
| B20 | Unknown / invalid effect enum | `RZRESULT_NOT_SUPPORTED` (50) or `INVALID_PARAMETER` `[RE shim.cpp:120-137]`, `[E]` | Logs `unknown_effect`, returns SUCCESS (`cs:711`, `860-862`) | DIFFERENT (deliberate leniency) | harness |
| B21 | Return-code vocabulary | `RzErrors.h`: SUCCESS 0, INVALID -1, ACCESS_DENIED 5, INVALID_PARAMETER 87, NOT_SUPPORTED 50, RESOURCE_DISABLED 4309, DEVICE_NOT_CONNECTED 1167, ALREADY_INITIALIZED 1247, SERVICE_NOT_ACTIVE 1062, NOT_VALID_STATE 5023, DLL_NOT_FOUND 6023, DLL_INVALID_SIGNATURE 6033, etc. `[E]` | Only two constants; `cs:34` names **-1 as `RZRESULT_INVALID_PARAMETER`** (official: -1 is `RZRESULT_INVALID`, 87 is `INVALID_PARAMETER`) | DIFFERENT | grep `[E]` |

## C. Core types

| ID | Item | Official behaviour (source) | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| C01 | `COLORREF` = `0x00BBGGRR` (alpha ignored); REST uses same BGR integers | `[T]`, `[R]` | `gu:74-80` `ColorRefToRgb8` | MATCH | Static red `RGB(255,0,0)` shows red |
| C02 | `RZRESULT` = `LONG`, `RZEFFECTID`/`RZDEVICEID` = `GUID` | `[T]` | `cs:28-31` | MATCH | - |
| C03 | `APPINFOTYPE` | see B02 | `cs:38-45` | DIFFERENT | - |
| C04 | Colour sentinel `0x01000000` marks key as "valid" in `CUSTOM_KEY` Key layer | `[T:385-386]` | `cs:73` `COLOR_VALID` | MATCH | - |

## D. Generic `CreateEffect`

| ID | Item | Official behaviour (source) | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| D01 | Generic `EFFECT_TYPE`: NONE 0, WAVE 1, SPECTRUMCYCLING 2, BREATHING 3, BLINKING 4, REACTIVE 5, **STATIC 6**, CUSTOM 7, RESERVED 8, INVALID 9 | `[T:33-45]` | `cs:47-52` defines only NONE 0, **STATIC 4**, CUSTOM 7 -> a real STATIC (6) is unrecognised, a real BLINKING (4) is treated as STATIC | DIFFERENT | Harness: `CreateEffect(KEYBOARD_GUID, 6, &color, NULL)` should light; shim logs `CreateEffect_unknown` |
| D02 | `pParam` meaning follows the device class of `DeviceId` (generic id mapped to that device's struct) | `[RE commonData.h:12-31, shim.cpp:162-163]`, `[A:1788-1860]` | `cs:741-753` STATIC reads a bare `COLORREF`; CUSTOM **always** reads the keyboard 6x22 struct, regardless of device (mouse/headset buffers get over-read) | DIFFERENT | Harness: CUSTOM on mouse GUID |
| D03 | `GUID_NULL` target = all devices `[RE shim.cpp:146-148]` | | `cs:499-504` -> Keyboard slot only | DIFFERENT | - |
| D04 | `pParam == NULL` with NONE (turn off) | NONE needs no param | `cs:723-725` returns SUCCESS for any NULL param, so NONE does nothing | DIFFERENT | - |
| D05 | Legacy generic CUSTOM struct sizes (30x30) | `[T:93-100]` | not handled | MISSING | very old titles only |

## E. Effect types per device class

Official enum values from `[T]`; shim enums `cs:56-69`, `145-156`, `188-195`, `231-238`, `264-272`, `320-325`.

### E1. Keyboard (grid 6 x 22) - `[T:318-331]`

| ID | Effect | Official behaviour | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| E01 | Enum values NONE0 BREATHING1 CUSTOM2 REACTIVE3 STATIC4 SPECTRUMCYCLING5 WAVE6 RESERVED7 (starlight) CUSTOM_KEY8 CUSTOM2 9 INVALID10 | `[T:318-331]` | `cs:56-69` | MATCH | - |
| E02 | `CHROMA_NONE` | Turns this device's Chroma output **off** (black) | `cs:642-646` logs and returns; the last frame stays lit | DIFFERENT | Menu/exit/death in DOOM: keyboard should go dark; check capture log shows `NONE` followed by no clear |
| E03 | `CHROMA_STATIC {Color}` | Whole keyboard one colour | `cs:652-658` -> 1x1 grid | PARTIAL | Killing Floor 2 style flat states; verify plugin broadcasts 1x1 across keys |
| E04 | `CHROMA_CUSTOM {Color[6][22]}` | per-key colours, `RZKEY` row = HIBYTE, col = LOBYTE | `cs:693-702` raw 6x22 | MATCH | DOOM / DubWars |
| E05 | `CHROMA_CUSTOM_KEY {Color[6][22], Key[6][22]}` | `Key` overlay cell wins when `0x01000000` set `[T:385-386]` | `cs:448-468`, `704-708` merges to one grid | MATCH | Games using `CUSTOM_KEY` (Unity SDK demo) |
| E06 | `CHROMA_CUSTOM2` extended (`v2`) `{Color[8][24], Key[6][22]}` | `[T:407-418]`, `[CP:836-876]`, `[R]` | `cs:693-702` treats it as the old `[6][22]` buffer: stride 22 vs 24 -> garbled image, `Key` ignored | DIFFERENT | Any `CChromaEditor`/Unity title using `CUSTOM2` (modern default) |
| E07 | `CHROMA_BREATHING {Type(1 two-colour,2 random), Color1, Color2}` | device animates between colours | `cs:659-665` -> 1x2 grid (c1,c2); type + animation dropped | PARTIAL | harness |
| E08 | `CHROMA_REACTIVE {Duration(0-3), Color}` | keys flash on press, fade over duration | `cs:666-670` -> whole keyboard solid `Color`; duration dropped | PARTIAL | harness |
| E09 | `CHROMA_RESERVED` = starlight `{Type, Color1, Color2, Duration}` | random twinkle | `cs:671-678` -> 1x2 grid | PARTIAL | harness |
| E10 | `CHROMA_SPECTRUMCYCLING` | rainbow cycle forever | `cs:679-684` -> solid grey `0xAAAAAA` | PARTIAL | harness |
| E11 | `CHROMA_WAVE {Direction 0 none, 1 L->R, 2 R->L}` | animated wave | `cs:685-692` -> solid olive `0x00AAAA`; direction logged only | PARTIAL | harness |

### E2. Mouse (9 x 7 virtual grid; legacy 30-LED array) - `[T:484-496]`

| ID | Effect | Official behaviour | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| E12 | Enum values NONE0 BLINKING1 BREATHING2 CUSTOM3 REACTIVE4 SPECTRUMCYCLING5 STATIC6 WAVE7 CUSTOM2 8 | `[T:484-496]` | `cs:145-156` | MATCH | - |
| E13 | `STATIC` / `BLINKING {LEDId, Color}` | `LEDId` selects scroll/logo/backlight/strip/all (`RZLED`, 0xFFFF = all) `[T:439]` | `cs:773-777` ignores `LEDId`, paints whole mouse | PARTIAL | Warframe / KF2 single-LED mouse states |
| E14 | `BREATHING {LEDId, Type, Color1, Color2}` | animated | `cs:779-785` -> 1x2 grid | PARTIAL | harness |
| E15 | `CUSTOM {Color[30]}` indexed by LED id | `[T]` | `cs:786-794` -> 1x30 | PARTIAL | order semantics not labelled |
| E16 | `CUSTOM2 {Color[9][7]}` | `RZLED2` row = HIBYTE, col = LOBYTE `[T:460-461]` | `cs:795-803` raw 9x7 | MATCH | Cat Quest II / DOOM |
| E17 | `REACTIVE` / `SPECTRUMCYCLING` / `WAVE` | animated | `cs:805-810` -> solid grey | PARTIAL | harness |

### E3. Mousepad (15 LEDs; v2 = 20 LEDs) - `[T:605-615, 651-659]`

| ID | Effect | Official behaviour | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| E18 | Enum values NONE0 BREATHING1 CUSTOM2 SPECTRUMCYCLING3 STATIC4 WAVE5 CUSTOM2 6 | `[T:605-615]` | `cs:188-195` lacks `CUSTOM2` | PARTIAL | - |
| E19 | `CUSTOM {Color[15]}`, `STATIC`, `BREATHING` | LED 0-4 right, 5-9 bottom, 10-14 left (perimeter) `[T:~631]` | `cs:880-899` 1x15 | PARTIAL | perimeter geometry is not described to the plugin |
| E20 | `CUSTOM2 {Color[20]}` (Firefly V2 / Goliathus) | `[T:651-659]` | not handled -> `unknown_effect`, frame dropped | MISSING | Warframe / any v2-pad user |
| E21 | `WAVE {Direction}`, `SPECTRUMCYCLING` | animated | `cs:900-904` grey | PARTIAL | harness |

### E4. Headset (5 LEDs) - `[T:575-583]`

| ID | Effect | Official behaviour | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| E22 | Enum NONE0 STATIC1 BREATHING2 SPECTRUMCYCLING3 CUSTOM4 | `[T:575-583]` | `cs:231-238` | MATCH | - |
| E23 | `CUSTOM {Color[5]}` and `STATIC` | `[T]` | `cs:832-857` | MATCH | headset-enabled title |
| E24 | `BREATHING` payload | official struct is **`{COLORREF Color}`** `[T]` | `cs:243-253` declares `{Type, Color1, Color2}` and reads 12 bytes (`cs:840-845`) from a 4-byte buffer (over-read, wrong colour) | DIFFERENT | harness with 4-byte struct under page guard |
| E25 | `SPECTRUMCYCLING` | animated | `cs:854-858` grey | PARTIAL | harness |

### E5. Keypad (4 x 5) - `[T:670-680]`

| ID | Effect | Official behaviour | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| E26 | Enum NONE0 BREATHING1 CUSTOM2 REACTIVE3 SPECTRUMCYCLING4 STATIC5 WAVE6 | `[T:670-680]` | `cs:264-272` | MATCH | - |
| E27 | `CUSTOM {Color[4][5]}` (Tartarus: only cell [0][0] meaningful as whole pad) | `[T]` | `cs:945-953` raw 4x5 | PARTIAL | Tartarus semantics not signalled |
| E28 | `BREATHING` / `REACTIVE` / `WAVE` / `SPECTRUMCYCLING` / `STATIC` | animated / solid | `cs:932-958` placeholders | PARTIAL | harness |

### E6. Chroma Link (5 LEDs) - `[T:735-745]`

| ID | Effect | Official behaviour | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| E29 | Enum NONE0 CUSTOM1 STATIC2 | `[T:735-745]` | `cs:320-325` | MATCH | - |
| E30 | `CUSTOM {Color[5]}` / `STATIC` | `[T]` | `cs:980-996` | MATCH | Quake Champions (Chroma Link listed in Workshop) |

### E7. Cross-class behaviour

| ID | Item | Official behaviour | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| E31 | `CHROMA_NONE` on **every** class (mouse, mousepad, headset, keypad, chroma link) | `CreateXEffect(CHROMA_NONE, NULL, &id); SetEffect(id)` is Razer's own "clear" pattern `[CP:582-623]` | Each `Create*` returns early with SUCCESS and no id/clear (`cs:766-771`, `821-831`, etc.) -> lights persist; the later `SetEffect(garbage)` is a no-op | DIFFERENT | Headset / mouse light stays on after game menu |
| E32 | Device-side animations (WAVE, SPECTRUMCYCLING, BREATHING, REACTIVE, STARLIGHT, BLINKING) run autonomously forever without further calls | `[W]`, `[R]` | One static placeholder frame is sent; no timer thread animates it | MISSING | Any game that "sets and forgets" a wave |

## F. Grid geometry and key mapping

| ID | Item | Official behaviour (source) | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| F01 | Keyboard = 6 rows x 22 cols; `RZKEY` = `(row<<8) or col`, e.g. `RZKEY_ESC = 0x0001` `[T:177]`, `RZLED_LOGO = 0x0014` `[T:305]` | `[T]` | rows x cols passed through unchanged (`gu:200-201`, max 16x32) | MATCH | - |
| F02 | RZKEY -> VK/scancode -> key name table | `[T:177-305]` comments, Razer `Unity_KeyCodes` | None in shim or plugin (`rg RZKEY\|RZLED` in repo: 0 hits) | MISSING | Needed for per-key 3D layout remap |
| F03 | Mouse `RZLED2` 9x7 grid (`SCROLLWHEEL = 0x0203`, `LOGO = 0x0703`) | `[T:460-461]` | raw 9x7, unlabelled | PARTIAL | - |
| F04 | Mouse legacy 30-LED index = `RZLED` id (1 scroll, 2 logo, 3 backlight, 4-17 side strip) | `[T:439]` | 1x30 strip | PARTIAL | - |
| F05 | Mousepad perimeter order, headset L/R cup order, chroma link order | `[T]` comments | 1xN strips, order only implicit | PARTIAL | - |
| F06 | Frame limits | up to 24 columns (CUSTOM2 `[T:407]`) | `gu:21-23` 16 x 32 cells max | MATCH | 8x24 fits |
| F07 | Six device slots (keyboard, mouse, mousepad, headset, keypad, chroma link) | Real list also has speakers (7), system (6), "all" (255) | speakers fold into Headset slot (`cs:531-540`) | PARTIAL | Nommo / Kraken Kitty titles |

## G. Device GUIDs / `QueryDevice`

| ID | Item | Official behaviour (source) | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| G01 | `RzChromaSDKDefines.h` device GUIDs (34 product GUIDs incl. KRAKEN_KITTY, NOMMO, CHROMABOX) | `[D]` | `cs:499-557` classifies every non-keyboard GUID; all keyboards fall into the `Keyboard` default | MATCH | Compare list against `[D]` |
| G02 | Unknown GUID | real: `DEVICE_NOT_CONNECTED` | treated as keyboard, `Connected=1` | PARTIAL | - |

## H. Synapse behaviour, threading, timing

| ID | Item | Official behaviour (source) | Our shim | Status | How to verify |
|---|---|---|---|---|---|
| H01 | App priority: one Chroma app owns the lights at a time, others' effects are accepted but not shown; user-ordered priority list; notifications can borrow focus | `[GS README.md:515]`, `[W]` | Arbitration is in the plugin; shim uses source name = exe basename, 23-char limit (`cs:362-386`) and no `IsActive` | UNKNOWN | Two games at once; check which GW session wins |
| H02 | Effects **replace** per device (no blending across apps); in-app layering only via `CUSTOM_KEY` base+overlay | `[T:385-386]`, `[R]` | last frame per slot replaces (`gu:191-236`) | MATCH | - |
| H03 | Lights persist after `DeleteEffect`; released at `UnInit` / process exit | `[W]` | `cs:1002-1015`, `619-632`, DETACH async EndSession `cs:590-600` | MATCH | Kill game from Task Manager; session ends |
| H04 | Timing: wait ~100 ms after init before first effect; event/haptic path rate-limited | `[W]`, `[GS README.md:226-243]` | non-blocking; auto-flush 15 ms (`gu:25`), `PushFramesAsync` keeps only latest pending (`gu:232`) | PARTIAL | high-FPS custom animation (DubWars beat sync) |
| H05 | Thread safety | Undocumented in sources found | `g_fx_mutex` around effect map (`cs:490-492`, `1005-1007`); `g_initialized` is a plain bool | UNKNOWN | multi-threaded harness |
| H06 | REST/WebSocket entry points (`http://localhost:54235/razer/chromasdk`, 1 s heartbeat, 15 s timeout, CUSTOM2 JSON) | `[R]` | none | MISSING | Browser/Node/Wyvrn-REST game |

---

## Status of the top-10 (updated 2026-12-17, built but not yet run in a game)

| # | Gap | Status |
|---|-----|--------|
| 1 | `CHROMA_NONE` never clears (E02, E31) | **Fixed** for every device class: NONE is a black frame; with an id it waits for `SetEffect` |
| 2 | No `RzChromatic*.dll`, `IsActive`/`IsConnected`/`SetEventName`, VERSIONINFO | Open (needs the modern export list; not guessed) |
| 3 | `SetEffect` semantics (B07, B08) | **Fixed**: a non-null id gets a fresh GUID written back and the frame is held until `SetEffect`. `OPENRGB_GW_RAZER_APPLY_ON_CREATE=1` restores the old "also apply on create". Stored effects are capped at 1024 |
| 4 | Keyboard `CUSTOM2` read as 6x22 (E06) | **Fixed** as 8x24 colour matrix (layout from the audit's header notes; unverified against a real title). Mousepad `CUSTOM2` (E20) still open |
| 5 | Generic `CreateEffect` (D01-D04) | **Fixed**: STATIC = 6 (4 kept as a solid), NONE clears, GUID_NULL targets every device for solids, CUSTOM is parsed per device class. Mouse generic CUSTOM is logged as unhandled (layout unverified) |
| 6 | Hardware effects are static placeholders | Open (needs a time dimension in GW01) |
| 7 | Headset `BREATHING` struct (E24) | **Fixed** (single `Color`). Mouse `LEDId` (E13) still ignored |
| 8 | Return codes (B21, B12) | **Partly fixed**: `-1` is `RZRESULT_INVALID`, 87 is `INVALID_PARAMETER`, ChromaLink reports type 8. Init/QueryDevice/unknown-id leniency kept on purpose |
| 9 | Key/LED identity metadata | Open |
| 10 | `APPINFOTYPE` wide chars (B02) | **Fixed** (wide layout, guarded read of the title) |

Also done: static CRT, spectrum-cycling with a NULL parameter now lights the placeholder instead of being dropped.

## Top-10 gap report (priority = impact on real games x likelihood)

1. **`CHROMA_NONE` never clears (E02, E31).** Every class returns early; menu/death/pause "go dark" calls leave stale colours. Fix: treat NONE as `MakeSolid(black)` + still write `*pEffectId` so the following `SetEffect` works.
2. **No `RzChromatic64.dll` / `RzChromatic.dll` build or alias, no `IsActive` / `IsConnected` / `SetEventName`, no VERSIONINFO (A03-A05, B15-B17, A14).** Every Unity/Unreal title using Razer's current `CChromaEditorLibrary`/UnityNative bypasses the shim; the installer and `GAME_WRAPPERS.md:45` claim otherwise.
3. **`SetEffect` semantics inverted (B07, B08).** Non-null `pEffectId` applies at create time; pre-created effect pools therefore all fire immediately and the last created wins.
4. **Keyboard `CUSTOM2` (8x24 + Key[6][22]) read as 6x22; mousepad `CUSTOM2` (20 LEDs) dropped (E06, E20).** Modern plugin default path -> garbled or missing frames.
5. **Generic `CreateEffect` is wrong (D01-D04):** `CHROMA_STATIC` hard-coded as 4 (official 6), CUSTOM always parsed as keyboard, `GUID_NULL` treated as keyboard, NONE ignored.
6. **Hardware effects are one static placeholder (E07-E11, E14, E17, E21, E25, E28, E32).** No time dimension: WAVE/SPECTRUM/BREATHING/REACTIVE/STARLIGHT/BLINKING all become a flat colour; games relying on "set and forget" look dead.
7. **`Headset::BREATHING` struct mismatch (E24)** -> over-read; **mouse `LEDId` ignored (E13)** -> single-LED states paint the whole mouse.
8. **Return codes / lifecycle lenient or mislabelled (B01, B09, B11, B12, B18-B21):** always SUCCESS, "-1 = INVALID_PARAMETER" naming, ChromaLink reported as SYSTEM, devices always "connected".
9. **No key/LED identity metadata (F02-F05, F07):** only rows x cols reach the plugin; per-key 3D remix needs the RZKEY/VK name table and device layout descriptors (mousepad perimeter, Tartarus single-cell, mouse RZLED2).
10. **`APPINFOTYPE` is wrong (B02, C03)** (wide chars); `SupportedDevice`/`Category` unused; no REST entry point (H06); registry version triple arbitrary (A10) and HKCU/signature behaviour unverified (A06, A11).

## Test titles (documented as using Chroma)

| Title | Documented as Chroma title | Notes for shim testing |
|---|---|---|
| DOOM (2016) | `[CAT]` "Doom"; our `common/gw_session_catalog.txt` lists `DOOMx64.exe`; verified in `razer/README.md:38` | per-key CUSTOM, menu/death -> good NONE test (E02). Single-player only; avoid multiplayer anti-cheat |
| DubWars | `[CAT]` "DubWars"; `razer/README.md:38` | rhythm-synced rapid frames -> timing/flush test (H04) |
| Cat Quest / Cat Quest II | `[CAT]`; `razer/README.md:38` (x86) | Colore-based -> exercises the legacy DLL path and registry gate (A01, A02, A09) |
| Obduction | `[CAT]` "Obduction"; `gw_session_catalog.txt:23` | Unreal; useful to check whether an Unreal build loads `RzChromaSDK64` or `RzChromatic64` |
| Rise of the Tomb Raider | `[CAT]` (needs "Razer Chroma Effects" enabled in options) | reported to use effects/animation; try for hardware effect usage (E32) |
| Unreal Tournament (early access) | `[CAT]` | Unreal plugin path, likely RzChromatic -> A03 check |
| Killing Floor 2 | `[CAT]` | flat state colours across devices -> STATIC/NONE per class (E03, E13, E31) |
| Warframe, Quake Champions | `[CAT]` | Warframe: mouse/mousepad/headset; Quake Champions: Chroma Link. Both online with anti-cheat/DRM risk - lab use only |
| Razer samples (best deterministic test) | `razerofficial/CSDK_ChromaGameSample`, `CSDK_SampleApp`, `Colore` samples | exercise every effect type; the sample app verifies the signature path (A06) |
| Overwatch, Apex, Battlefield, Fortnite | official GUID `OVERWATCH_KEYBOARD` in `[D]` | **do not** use: DLL replacement + anti-cheat |

## Effect intent (what can be re-rendered in 3D vs what is flattened today)

| Effect | Semantic intent | Shim today |
|---|---|---|
| `STATIC` | uniform device colour | 1x1 broadcast (fine) |
| `CUSTOM` / `CUSTOM2` / `CUSTOM_KEY` | per-LED image (the data a 3D mapper wants) | raw grid; v2 layouts broken (E06, E20) |
| `WAVE {Direction}` | travelling gradient with direction | solid grey/olive; direction only logged |
| `SPECTRUMCYCLING` | continuous hue rotation, no parameters | solid grey |
| `BREATHING {Type, C1, C2}` | sinusoidal fade between colours / random | 1x2 pair, no animation |
| `BLINKING` (mouse, generic) | on/off flash of one colour | treated as STATIC |
| `REACTIVE {Duration, C}` | per-key press response (needs input events, not available to a shim) | solid colour |
| `STARLIGHT {Type, C1, C2, Duration}` | random twinkle | 1x2 pair |
| `LEDId` (mouse) / device class / `GUID_NULL` | **spatial targeting** (which LED / which device) | dropped / forced to keyboard |

Suggested direction (not implemented here): add an optional "effect intent" record to the GW01 frame
(effect id + params + start time) so the plugin can synthesise WAVE / SPECTRUM / BREATHING in 3D space,
or have the shim animate them with a small timer thread.

## Not accessed / not verified

- Razer C++ SDK HTML docs (`assets.razerzone.com/dev_portal/C++/html/*`) -> HTTP 403 even with browser UA; REST docs, Wyvrn docs and Razer's GitHub headers were used instead.
- Real Synapse behaviour for uninitialised calls, double `Init`, unknown effect ids and `SetEffect` on missing ids was not observable here (no Synapse) -> rows marked UNKNOWN/PARTIAL.
- HKCU Razer keys, true System32 DLL layout, Authenticode requirements of individual games: no primary source.
- No binary disassembly was done (as instructed); only `dumpbin /exports`, headers and docs.
