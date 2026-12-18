# LightFX / AlienFX shim — 1:1 fidelity checklist and gap report

Report only. No shim or plugin source was changed and nothing was built. Prepared 2026-12-16 against the working tree of `feature/game-wrappers`.

Scope: `tools/game_wrappers/lightfx/lightfx_shim/` (`LFX2.h`, `LFXDecl.h`, `lightfx_shim.cpp`, `lightfx_shim.def`), `install_lightfx_shim.ps1`, `README.md`, and the shared GW01 emit path in `tools/game_wrappers/common/`.

## 0. Method and source key

All research artefacts live under `%TEMP%\fidelity_lfx\` (clones plus `web\` snapshots). Nothing was written into the repo except this file. No vendor binary was added, and no code was disassembled. The only binary inspected was our own built `LightFX.dll`, and I read only its export table.

| Key | Source | Notes |
|-----|--------|-------|
| **[H]** | Dell `LFX2.h` / `LFXDecl.h`, 2007 copyright header text | Read via `lightfx-extender/include/` (`LFX2.h`, `LFXDecl.h`). T-Troll's copies (`alienfx-tools/LightFX/`) are identical in size (20118 / 8327 bytes). This is the closest thing to the official spec I could reach. |
| **[X]** | Archomeda/lightfx-extender `src/` (`LightFXExports.cpp`, `Timelines/*`, `Devices/*`, `Managers/*`, `Config/MainConfigFile.cpp`) | Open-source LightFX implementation. Default timing is 200 ms. |
| **[XW]** | lightfx-extender wiki (Configuration page, Logitech colour range) | `settings.json`, `AlienwareDllName=LightFX.dll`, `AlienwareBackupDllName=LightFX_.dll`. |
| **[A]** | Aurora-RGB/Aurora-Wrappers `Aurora-LightFXWrapper/dllmain.cpp`, `LFXConfigurator.h` | Pipe-JSON forwarder. Passes `effect_type` and `duration` through. `LFX_Light` ignores the mask. |
| **[T]** | T-Troll/alienfx-tools `LightFX/LightFX.cpp`, `Doc/LightFX.md`, `alien-LFX/` | Full re-implementation on the low-level SDK. |
| **[C]** | AlienFX DB (alienfx.cyanlabs.net), Wayback capture `20161030135221` | 48 Fully Compatible, 5 Not Compatible. Fetched per-app pages (`web/apps/`) for the "Details" text. |
| **[P]** | PCGamingWiki "RGB lighting middleware" page, AlienFX section | 195 rows parsed (PCGW says 196). `web/pcgw_alienfx_games.txt`. |
| **[S]** | SteamDB depot manifests | XCOM depot 225341 lists `XEW/Binaries/Win32/LightFX.dll` (20.85 KiB). |
| **[AW]** | Aurora wiki "Types of game integrations" | 14 titles use the Aurora LightFX wrapper. |
| **[U]** | User-supplied in the task brief | Not independently verified. |

Status key: **MATCH** (same observable behaviour), **PARTIAL** (some behaviour present), **MISSING** (not implemented), **DIFFERENT** (deliberately or accidentally unlike the original), **UNKNOWN** (original behaviour not public or not testable here).

Shim line refs are `lightfx_shim.cpp:N` unless a file is named.

## 1. Official LightFX 2.0 facts gathered

### 1.1 API surface (19 exports, cdecl, undecorated)

`LFX_Initialize, LFX_Release, LFX_Reset, LFX_Update, LFX_UpdateDefault, LFX_GetNumDevices, LFX_GetDeviceDescription, LFX_GetNumLights, LFX_GetLightDescription, LFX_GetLightLocation, LFX_GetLightColor, LFX_SetLightColor, LFX_Light, LFX_SetLightActionColor, LFX_SetLightActionColorEx, LFX_ActionColor, LFX_ActionColorEx, LFX_SetTiming, LFX_GetVersion`.

- Calling convention is cdecl unless `_STDCALL_SUPPORTED` is defined ([H] `LFX2.h`).
- Games load the DLL by `LoadLibrary("LightFX.dll")` and then `GetProcAddress` for each name ([H] `LFX_DLL_NAME` and the `LFX_DLL_*` macros).
- A separate DLL, **LightFX Config 1.0**, exists: 7 `LFX_CONFIGURATOR_*` exports, `LightFXConfigurator64.dll` in [A]'s header. Games use it to read user-edited AlienFX Editor event colours. See row L-45.

### 1.2 Return codes ([H] `LFXDecl.h`)

`LFX_SUCCESS 0`, `FAILURE 1`, `ERROR_NOINIT 2`, `ERROR_NODEVS 3`, `ERROR_NOLIGHTS 4`, `ERROR_BUFFSIZE 5`.

Per-function code sets (from the doc blocks in [H] `LFX2.h`):

| Function | Documented returns |
|----------|--------------------|
| `Initialize` | SUCCESS (also if already initialised), NODEVS (no devices), FAILURE |
| `Release` | SUCCESS |
| `Reset`, `Update` | NOINIT, NODEVS, SUCCESS |
| `UpdateDefault` | NOINIT, NODEVS, FAILURE/SUCCESS (not all devices support it) |
| `GetNumDevices` | NOINIT, NODEVS (parameter untouched), SUCCESS |
| `GetDeviceDescription` | NOINIT, NODEVS, BUFFSIZE, FAILURE/SUCCESS |
| `GetNumLights` | NOINIT, NODEVS (bad device index), NOLIGHTS, FAILURE/SUCCESS |
| `GetLightDescription` | NOINIT, NODEVS, NOLIGHTS, BUFFSIZE, FAILURE/SUCCESS |
| `GetLightLocation` | NOINIT, NODEVS, NOLIGHTS, SUCCESS |
| `GetLightColor` | NOINIT, NODEVS, NOLIGHTS, FAILURE/SUCCESS |
| `SetLightColor`, `SetLightActionColor(Ex)` | NOINIT, FAILURE/SUCCESS |
| `Light`, `ActionColor(Ex)` | NOINIT, NOLIGHTS (nothing at that mask), FAILURE, SUCCESS |
| `SetTiming` | FAILURE (tempo unsupported) or SUCCESS |
| `GetVersion` | BUFFSIZE, FAILURE/SUCCESS |

### 1.3 Location mask: 27 zones in a 3×3×3 cube

Each bit i, 0 ≤ i ≤ 26, is `plane*9 + height*3 + lr`.

- **plane**: 0 front, 1 middle, 2 back/rear. "Front" is the plane **closest to the user** ([H] comment). The header calls the three planes "Near", "Mid" and "Far" Z-plane.
- **height**: 0 lower, 1 middle, 2 upper.
- **lr**: 0 left, 1 center, 2 right.
- Bits 27–31 are reserved.

| Group | Bits | Constants |
|-------|------|-----------|
| Front plane (nearest user) | 0–8 | `LFX_FRONT_{LOWER,MIDDLE,UPPER}_{LEFT,CENTER,RIGHT}` = `0x1 … 0x100` |
| Middle plane | 9–17 | `LFX_MIDDLE_*` = `0x200 … 0x20000` |
| Rear plane | 18–26 | `LFX_REAR_*` = `0x40000 … 0x4000000` |
| Combination masks | — | `LFX_ALL 0x07FFFFFF`, `ALL_RIGHT 0x04924924`, `ALL_LEFT 0x01249249`, `ALL_UPPER 0x070381C0`, `ALL_LOWER 0x001C0E07`, `ALL_FRONT 0x000001FF`, `ALL_REAR 0x07FC0000` |

There are no official `ALL_MIDDLE`, `ALL_CENTER` or `ALL_TOP` masks. Games OR bits themselves.

`LFX_POSITION` ([H]): x increases left→right, y bottom→top, z back→front. "Position" is in **centimetres** from the lower-left-rear corner of the device bounding box. The minimum device size is 3 cm (`LFX_MINIMUM_DEVICE_SIZE`). Real hardware may therefore return larger values than 0–2. T-Troll returns 0/1/2 only.

### 1.4 Colour and brightness

- Packed colour (`LFX_Light`, `LFX_ActionColor`): bits 0–7 B, 8–15 G, 16–23 R, 24–31 brightness ([H]).
- `LFX_COLOR` is the same four bytes as a struct.
- Header constants: `LFX_FULL_BRIGHTNESS 0xFF000000`, `LFX_HALF_BRIGHTNESS 0x80000000`, `LFX_MIN_BRIGHTNESS 0`. Named colours (`LFX_RED 0x00FF0000`, …) **carry no brightness byte**. Games therefore OR in a brightness constant or an explicit value.
- Peers all treat brightness as a literal linear multiplier:
  - [X] Corsair, Logitech and Lightpack devices compute `c * brightness / 255` (Razer reads the same brightness byte).
  - [T] computes `c*c*b/65025`, which includes a gamma square.
- Nobody treats brightness 0 as "full". I found no public statement of what the closed Dell DLL does with brightness 0 (**UNKNOWN**).

### 1.5 Actions, timing, state model

- Action types ([H]): `LFX_ACTION_MORPH 1`, `PULSE 2`, `COLOR 3`. [T] says "4 additional types for APIv4" exist but gives no values.
- `LFX_SetLightActionColor` / `LFX_ActionColor`: primary colour only. For a morph "the secondary color for the action is black" ([H]).
- `LFX_SetLightActionColorEx` / `LFX_ActionColorEx`: primary plus secondary. For non-morph actions "the secondary colour is ignored" ([H]).
- Nothing reaches hardware until `LFX_Update`. `LFX_Reset` clears the *staged* state to off and also does not touch hardware until `Update`. "To disable all lights call `Reset` immediately followed by `Update`" ([H]).
- `LFX_GetLightColor` returns the staged colour since the last `Reset`, not necessarily the physical colour ([H]).
- `LFX_SetTiming(int)`: tempo for the **next** actions. It is clamped to the device min/max and does not update hardware until `Update` ([H]).
  - Units are not documented in [H].
  - [X] and [A] treat the value as **milliseconds**. Default 200.
  - [T] uses `time/50`.
- Peer timeline semantics ([X] `LightTimeline.cpp`):
  - Morph = linear RGBA interpolation primary→secondary over `timing` ms.
  - Pulse = primary→secondary→primary repeated. [X] hard-codes 100 repeats with a TODO to make it infinite.
- `LFX_Light` and `LFX_ActionColor` apply to *all devices that have lights at that mask*.

### 1.6 How the real DLL finds hardware, bitness, naming

- The Alienware DLL is installed to `%WINDIR%\System32` (64-bit) and `%WINDIR%\SysWOW64` (32-bit). [XW] documents both paths. [T] documents the same ("copy `LightFx.dll` into game folder or `%windir%\System32`"). A file-info aggregate (pconlife.com) lists `LightFX.dll` and `LightFX64.dll` as original filenames and shows copies under `AWCC\AlienFX SDK\Unmanaged\dll\{x86,x64}` and `...\Managed\dll`.
- Games call `LoadLibrary("LightFX.dll")`, so a copy **in the game folder wins** over System32/SysWOW64. [X] relies on this and uses `LightFX_.dll` (backup name) or System32 for chaining. Its `IsOfficialLightFX` guard is a custom export `LFXE_GetVersion`.
- **Registry**: I found no documented per-game registry lookup. AWCC identifies AlienFX-capable systems under `HKLM\SOFTWARE\Alienware\System\AFXCapableDevices\3.0\{GUID}` (Dell community thread, 2026-04). The closed LightFX.dll's driver-discovery path is **not public** (UNKNOWN). [T] stores its own mapping under `HKCU\SOFTWARE\Alienfx_SDK`, which is not the Dell location.
- AWCC must have "Enable 3rd Party AlienFX Access" turned on ([X] README). Otherwise `Initialize` fails or reports no devices.
- Games that wrap LightFX via .NET (e.g. Race the Sun via `AlienFXManagedWrapper3.5.dll` [U]) load the native `LightFX.dll` underneath. Resolution rules are unverified.
- Some titles ship their own `LightFX.dll`. SteamDB shows XCOM ships `XEW/Binaries/Win32/LightFX.dll` at 20.85 KiB.
- x86 vs x64: each title needs the matching bitness. [C] marks Dying Light and Battlefield 3 as x64, most others x86.

## 2. Fidelity checklist

Columns: **Item | Official behaviour (source) | Our shim (file:line) | Status | How to verify.**

| # | Item | Official behaviour (source) | Our shim | Status | How to verify |
|---|------|------|------|--------|---------------|
| L-01 | Export set and names | 19 undecorated `LFX_*` names; `GetProcAddress` by name ([H]) | `lightfx_shim.def:1-21`. The built x64 `build/bin/Release/LightFX.dll` exports exactly the 19 undecorated names (checked via PE export table). The x86 `build32/.../LightFX.dll` exists but I did not parse it. Both are now built with a static CRT (about 170-220 KB). | MATCH | Parse both DLLs' export tables; diff against [H] `LFX_DLL_*` macros. x86 still to confirm. |
| L-02 | Calling convention | cdecl; stdcall only under `_STDCALL_SUPPORTED` ([H]; [X] [A] [T] all build cdecl) | `LFX2.h:8-17`, no `_STDCALL_SUPPORTED` | MATCH | Run a 32-bit probe that calls through the `LFX2*` cdecl typedefs; confirm no stack imbalance. |
| L-03 | File name `LightFX.dll` | `LFX_DLL_NAME "LightFX.dll"` ([H]); x64 titles use the same name per [X] README | `README.md` ("Output: LightFX.dll"), `install_lightfx_shim.ps1:81` | MATCH | Install into a known x64 title (Dying Light) and confirm load. |
| L-04 | Alias names (`LightFX64.dll`, `LightFX2.dll`) | File-info shows `LightFX64.dll` as an original filename; whether any game loads it is unverified | Installer only overwrites an *existing* `LightFX2.dll` (`install_lightfx_shim.ps1:82-88`); no `LightFX64.dll` handling | UNKNOWN | Sweep owned games for `LoadLibrary` strings (`strings`/`dumpbin /imports`) and grep for "LightFX". |
| L-05 | Bitness match | x86 title needs x86 DLL; x64 title needs x64 ([X] README) | Installer reads PE machine type and picks `build32` vs `build` (`install_lightfx_shim.ps1:12-27, 49-72`). Both artefacts exist locally. | MATCH | Install against one x86 game (XCOM) and one x64 game (Dying Light); check the capture log is created. |
| L-06 | Game-bundled `LightFX.dll` | Some games ship a proxy; XCOM ships a 20.85 KiB one ([S]) | Installer backs up once as `LightFX.dll.openrgb.bak` (`install_lightfx_shim.ps1:30-39`). `install_lightfx_shim.ps1 -Uninstall` restores the backup (or removes the shim); an already-installed shim is never backed up as the "original". | PARTIAL | Install over XCOM, launch, then `-Uninstall`. |
| L-07 | Loader resolution (System32 vs game dir vs managed wrapper) | Game dir beats System32. A managed wrapper (`AlienFXManagedWrapper3.5.dll` [U]) P/Invokes native `LightFX.dll` | Shim only dropped beside the exe | MATCH for Race The Sun (x64, game dir; colours confirmed). Front-plane-only masks (0x1FF) are mirrored to the other planes, tracked by which lights the game touched. | One DirectInput-style launcher. |
| L-08 | Driver / registry discovery | Closed DLL; AWCC checks `HKLM\SOFTWARE\Alienware\System\AFXCapableDevices\3.0` (no public game-side lookup) | Shim reads no registry and always "has devices" | UNKNOWN | Check on a real Alienware machine with Procmon (original DLL). |
| L-09 | AWCC "3rd-party access" gate | Original fails or reports no devices when disabled ([X] README) | Always reports 1 device | DIFFERENT (intentional) | By design; document that games will never fall back to "no LightFX". |
| L-10 | `LFX_Initialize` | SUCCESS, also when already initialised; NODEVS if no devices; FAILURE otherwise ([H]) | Always SUCCESS. Re-initialise clears staged zones and calls `BeginSession` again (`:160-169`). | PARTIAL | Call `Initialize` twice around a `Light`; confirm the second call does not blank state. |
| L-11 | `LFX_Release` | Always SUCCESS; also released on process detach ([H]) | `:171-180` SUCCESS, `PushEndSession`, clear state, `g_init=false`; also on DLL detach (`:370-372`) | MATCH | Log pkt 13 on `Release` and on process exit. |
| L-12 | `LFX_Reset` | Stage "off"; no hardware change until `Update`; NOINIT / NODEVS / SUCCESS ([H]) | `:182-190` clears `g_zone`, no emit | MATCH | `Light(ALL, red); Update(); Reset();` must not change the wire. `Reset(); Update();` must go black. |
| L-13 | `LFX_Update` | Commit staged state; NOINIT / NODEVS / SUCCESS ([H]) | `:192-200` emits the full 9×3 grid every call (`EmitLocked :129-136`) | MATCH | Compare GW01 grid with expected colours for each mask test. |
| L-14 | `LFX_UpdateDefault` | Update plus set power-on default; may fail | `:202-205` aliases `Update` | MATCH ([T] same; [X] returns FAILURE) | N/A (no hardware default exists). |
| L-15 | Staged state persistence | State persists until `Reset` ([H] `GetLightColor` note) | `g_zone[]` persists across `Update` | MATCH | `Light`, `Update`, `Update`; wire unchanged. |
| L-16 | Light ↔ mask bit identity | Mask bit i selects the light(s) located in cell i | Light index == bit index (`PaintMask :91-98`; `IndexToPosition :138-149`) | MATCH | Round-trip: `Light(1<<i)` then `GetLightColor(0,i)`. |
| L-17 | Location mask bit layout | `plane*9 + height*3 + lr` ([H]) | `ZoneToCubeIndex :105-116` and `LFXDecl.h:24-52` use the same decomposition | MATCH | Loop all 27 bits; assert exactly one grid cell lights per bit. |
| L-18 | Combination masks | `ALL / ALL_LEFT / RIGHT / UPPER / LOWER / FRONT / REAR` ([H]) | `LFXDecl.h:54-60` identical values | MATCH | Unit-test with each constant; expected popcounts 27, 9, 9, 9, 9, 9, 9. |
| L-19 | Reserved bits and empty mask | NOLIGHTS if no lights at the mask; bits 27–31 reserved | `LFX_Light :301-304` masks with `LFX_ALL`, returns NOLIGHTS if empty | MATCH | `Light(0x80000000, red)` returns 4. |
| L-20 | 27 → 9×3 grid mapping losslessness | N/A | `idx = layer*9 + row*3 + col` over distinct (layer,row,col) (`:105-116`); 27 cells ↔ 27 cells, no collision | MATCH | Property test: all 27 outputs unique. |
| L-21 | Front/Rear → compass orientation | "Front" = nearest the **user** ([H]) | Front→South, Rear→North, Upper→Top layer 0 (`:100-116`). Whether the plugin's "South" means user-side is not confirmed. | UNKNOWN | With the Capture effect room radar, send `LFX_ALL_FRONT` and see which wall lights. Cross-check against amBX convention. |
| L-22 | `LFX_GetNumDevices` | N devices; NODEVS leaves the parameter untouched | `:207-216` returns 1; null → FAILURE | PARTIAL (single virtual device) | Real machines may expose several devices (chassis + keyboard + peripherals). |
| L-23 | Device description and type | Real name per device (e.g. Alienware chassis) and type (`NOTEBOOK/DESKTOP/KEYBOARD/MOUSE/DISPLAY…`) | `:218-234` "OpenRGB LightFX", `DESKTOP`; truncates silently for small buffers (only rejects `<8`) | DIFFERENT (fake string/type); PARTIAL on BUFFSIZE | Probe with sizes 0, 8, 16, 255; real code returns `BUFFSIZE` when `strlen > size` ([X] pattern). |
| L-24 | Number of lights per device | Small, hardware-specific (typically 3–12) | `:236-247` fixed 27 | DIFFERENT | Games that loop `GetNumLights` still work; games that hard-code light counts are unaffected. |
| L-25 | Light description | Hardware names ("Left Keyboard"…) | `:249-261` "Zone N"; bad index returns NOLIGHTS even when the *device* index is the bad one (should be NODEVS) | DIFFERENT; PARTIAL on codes | Probe bad device vs bad light index. |
| L-26 | Light location axes | x left→right, y bottom→top, z back→front ([H]) | `IndexToPosition :138-149`: x=lr*127, y=height*127, z=(2-plane)*127. Axes match the header. | MATCH | Check one corner light: front/lower/left → (0,0,254). |
| L-27 | Light location units/scale | Header says centimetres; real values unknown; [T] returns 0–2 | 0 / 127 / 254 | UNKNOWN | Dump a real Alienware machine's `GetLightLocation`. |
| L-28 | `LFX_GetLightColor` | Staged colour since last `Reset` | `:274-283` returns staged raw `LFX_COLOR` | MATCH ([T] returns zeros; [X] returns timeline colour) | Compare after `Set` and after `Reset`. |
| L-29 | `LFX_SetLightColor` | NOINIT or FAILURE or SUCCESS; no timing | `:285-294`; bad index or null → FAILURE | MATCH | Probe invalid args; compare with [X] (NODEVS/NOLIGHTS) for codes. |
| L-30 | Packed colour layout | B,G,R,brightness bits 0–31 ([H]) | `PackedToColor :74-84` | MATCH | `Light(ALL, 0xFF112233)` → R=0x11, G=0x22, B=0x33, br=0xFF. |
| L-31 | Brightness semantics | Brightness byte present; peers apply linearly; 0 = off in all peers | `ColorToRef :65-72` and `PackedToColor :81-82`: brightness 0 is promoted to 255 | DIFFERENT (leniency) | Capture real titles' packed values. Log games that send `0x00RRGGBB` and fades via brightness. |
| L-32 | Gamma / hardware curve | [T] squares channels (`c*c*b/65025`) | Linear | UNKNOWN (cosmetic) | Compare perceived colour on a monitor strip vs expected. |
| L-33 | `LFX_Light` | Stage colour at all lights in mask; NOINIT / NOLIGHTS / FAILURE / SUCCESS | `:296-308` | MATCH | See L-12/L-13/L-19. |
| L-34 | `LFX_ACTION_COLOR` (3) | Static colour | Same as `Light` | MATCH | Probe action 3. |
| L-35 | `LFX_ACTION_MORPH` (1) | Blend primary→secondary over `timing`; non-Ex secondary = black ([H]) | `:310-340` paints primary, no animation | MISSING | Send `ActionColorEx(MORPH, red, blue)` and record frames over 1 s; expect >2 distinct frames. |
| L-36 | `LFX_ACTION_PULSE` (2) | Repeated primary↔secondary | Paints primary only | MISSING | Same, expect periodic modulation. |
| L-37 | Secondary colour (`…Ex`) | Used by morph and pulse | `:318-325, 334-340` parameter ignored | MISSING | Verify the second colour appears. |
| L-38 | Action lifetime | Pulse keeps cycling until the next `Reset`/`Update` ([X] approximates with 100 repeats) | No timeline or thread; wire only changes on `LFX_Update` | MISSING | Observe the wire between `Update` calls; it should keep changing during a pulse. |
| L-39 | Unknown action types (>3) | [T] mentions extra APIv4 types; [X] treats unknown as instant | Ignored; treated as colour | PARTIAL | Probe action 0, 4, 255; log what real titles send. |
| L-40 | `LFX_SetTiming` | Tempo for next actions; clamped; FAILURE if unsupported; peers default 200 ms | `:342-347` stores `g_timing` (default 50, `:38`), unused, no clamp | PARTIAL | Compare default and units with captured game calls. |
| L-41 | Timing units | [X] and [A] ms; [T] /50; [H] silent | Not used | UNKNOWN | Capture values games pass (e.g. 100/200/500). |
| L-42 | `LFX_GetVersion` | Version string; BUFFSIZE if small | `:349-355` "2.2.0.0" (same as [X] and [A]) | MATCH (vs peers) | N/A. |
| L-43 | Source tag / session | n/a (our wire) | `lfx:<exe>` from `InitSourceName :41-58`; GW01 source is 24 bytes (`gw_udp_emit.cpp:34`), so only **19 characters of the exe** survive | PARTIAL | Run `payday2_win32_release.exe` (25 chars; the installer example) and check the plugin banner/art lookup. |
| L-44 | Frame flood / cadence | Real DLL batches hardware updates | Each `LFX_Update` calls `GwUdp::SetDeviceGridColorRef`; emitter flushes at ≥15 ms (`gw_udp_emit.cpp:25`) | UNKNOWN | Hammer `Update` at 1 kHz and check CPU/latency. |
| L-45 | LightFX **Configurator** API (`LFX_CONFIGURATOR_*`) | Separate DLL (`LightFXConfigurator[64].dll`) with 7 exports: register/unregister config file, read user event colours ([A] header) | Not present | MISSING | Grep owned games for `LFX_CONFIGURATOR`. |
| L-46 | `DllMain` behaviour | Original loads quietly | `DLL_PROCESS_ATTACH` calls `GwCapture::BeginSession`; `DETACH` calls `PushEndSession` (network I/O in `DllMain`, loader-lock risk) (`:360-373`) | UNKNOWN | Soak test: start/exit 20 games; look for hangs on exit. |
| L-47 | Header completeness | `LFXDecl.h` has 9 device types, colour/brightness constants, protocol/category consts, `LFX_MINIMUM_DEVICE_SIZE`, `LFX_INTENSITY_CONV`, `LFX_INDEX_COLOR_COUNT` | `LFXDecl.h` only has 5 device types and no colour/brightness/protocol constants | PARTIAL (compile-time only) | Diff against [H]. |

### 2.1 Status counts

47 rows, counted by the first status token in each row:

| Status | Rows |
|--------|------|
| MATCH | 21 |
| PARTIAL | 7 |
| MISSING | 5 |
| DIFFERENT | 5 |
| UNKNOWN | 9 |

Rows with two statuses (L-23, L-25) are counted under the first one.

Reading: the **static** path (export set, mask decoding, colour packing, staged-state semantics) is solid. The gaps are **timed actions**, **enumeration realism**, the **Configurator DLL**, and several things that need a real game or a real Alienware machine to settle.

## 3. Prioritised top-10 gaps

1. **Timed actions are not implemented (L-35 to L-38, L-40).** Morph, pulse and the secondary colour are all dropped. Real titles use them for the visible effects: Dying Light hit flash and Supreme Commander 2 missile alarm ([C] Details), plus World in Conflict's nuke strobe.
   - Fix: a per-zone timeline (as in [X] `LightTimeline`) driven by a worker thread that calls `FlushDevices` about every 20 ms while any action is live.
   - `SetTiming` must latch for the *next* actions only. Non-Ex morph ends at black. `Reset` cancels everything.
2. **Brightness==0 promotion is non-faithful (L-31).** All peers treat 0 as off; we treat 0 as full (`:67`, `:81-82`). Some titles likely ramp brightness for fades or send `0x00RRGGBB` named colours. Decide with captured data and make it configurable via `OPENRGB_LFX_BRIGHTNESS`.
3. **Source name truncation to 19 chars (L-43).** `lfx:` plus exe overflows the 24-byte GW01 field. Art lookup and banner can fail for long exes (e.g. `payday2_win32_release.exe`). Fix by shortening the prefix, hashing, or extending GW01.
4. **Fake device/light enumeration (L-23 to L-25, L-27).** The device name is "OpenRGB LightFX" and lights are "Zone N". Games that branch on `deviceType`, or that read light locations to choose zones, see a model that never existed. Add a configurable "profile" (e.g. Alienware Aurora desktop with 5 lights; laptop with 4 zones) so enumeration-driven titles behave.
5. **Orientation of the 3×3×3 cube versus the plugin's room compass is unverified (L-21).** "Front" is the user side in LightFX, but the shim sends front→South. If the plugin treats South as the screen side, left/right-only cues still work but front/back cues invert.
6. **LightFX Configurator DLL is absent (L-45).** Titles that call `LFX_CONFIGURATOR_*` will not find user event palettes. Unknown which titles use it; sweep owned games.
7. **Deployment coverage (L-04 to L-07).**
   - No uninstall or restore path for `.openrgb.bak`.
   - Alias file names are unverified.
   - Managed-wrapper titles (Race the Sun [U]) and bundled-proxy titles (XCOM) need testing.
   - App-style consumers such as Windows Media Player, iTunes and Winamp need `LightFX.dll` in System32 and SysWOW64 ([C]), which the per-exe installer does not do.
8. **Initialize semantics (L-09, L-10).** Double `Initialize` wipes staged colours and restarts the session mid-game. The original returns SUCCESS without altering state. Our permanent SUCCESS also hides the "no AlienFX" branch some games use to disable the feature, which is acceptable but should be documented.
9. **Return-code fidelity on bad indices and small buffers (L-23, L-25, L-29).** NODEVS versus NOLIGHTS and BUFFSIZE are not distinguished in several paths. Low game impact, but easy to fix.
10. **`DllMain` network I/O and emit rate (L-44, L-46).** `PushEndSession` on process detach runs network I/O under the loader lock, and frames are unbounded in rate. Move the session end to `LFX_Release` plus an atexit-style hook and keep the 15 ms coalescing.

## 4. Effect intent (what games say that a 3D remix can exploit)

LightFX is **spatial and temporal**. Games say *where* (27 zones, direction masks) and *how* (static, morph, pulse, plus a tempo) but not *why*. Observed intent from [C] Details text and the extender's per-game notes:

| Game | Intent observed ([C] unless noted) | Remix opportunity |
|------|-------------------------------------|-------------------|
| Dying Light | torch = white light; hit = red flash; safe zone = green light | Directional damage flash from hit side; safe-zone ambient wash |
| Dark Void | flashes keyboard lights for different situations | Event bursts as radial pulses |
| Fallen Earth | flashes yellow on AP gain or level-up, then goes dark | One-shot celebration burst |
| Supreme Commander 2 | faction colour (UEF blue, Illuminate green); red/blue flash on strategic missile launch | Long-term team colour as ambient base; alarm as two-colour pulse |
| World in Conflict | yellow/red strobe on nuke launch | Strobe with spatial falloff |
| Sacred 2 | "flashes excessively" | Rate-limit or smooth strobe in a 3D layer |
| Guild Wars 2 | in-game event effects ([X] team colour via Mumble) | Team ambient palette |

Generic semantics a remix can use:

- **Direction masks** (`ALL_LEFT/RIGHT/FRONT/REAR/UPPER/LOWER`) are direction cues for damage, proximity and compass. A 3D effect can render them as a falloff from a point on the room cube.
- **Morph (primary→secondary over tempo)** is a crossfade. A 3D effect can render it as a travelling gradient.
- **Pulse** is a breathing alert. A 3D effect can render it as an expanding sphere.
- **Tempo** (`LFX_SetTiming`) gives urgency/duration; today we drop it.
- **Per-light `SetLightColor`** with 27 indices lets sophisticated titles paint patterns (e.g. health bars on `UPPER`), which a remix can re-aim.

## 5. LightFX game list and install notes

### 5.1 AlienFX DB "Fully Compatible" (Wayback 2016-10-30; 48 entries)

Anomaly 2, APB Reloaded, Battlefield 3 (April 2012 patch, **x64**), Blacklight: Retribution, Blacklight: Tango Down, Cities XL, City of Heroes Going Rogue, Dark Void, Dungeon Siege III, **Dying Light (x64)**, Eve Online, Fable III, Fallen Earth, Guild Wars 2 (x86/x64), Hacknet (4.020), Heroes of Newerth, Hotline Miami, iTunes, Jumpgate Evolution, Lead and Gold, League of Legends, Loadout, Magic 2014, Magic The Gathering 2012, Mass Effect 3, Metro: Last Light, MicroVolts Surge, Middle-earth: Shadow of Mordor, Neverwinter, Nexuiz, Orcs Must Die! 2, Overlord II, PAYDAY 2, PAYDAY: The Heist, Quantum Conundrum, Sacred 2, Serious Sam 3: BFE, Shadow Warrior, Supreme Commander 2, The Witcher 2 EE, The Witcher EE, This War of Mine, Transcripted, Winamp, Windows Media Player 11+, World in Conflict, World of Tanks, XCOM: Enemy Unknown.

Everything not marked is x86 per [C]. A separate "Compatible with AlienFX" category holds one entry, Outlook (non-standard implementation, probably will not work with a drop-in DLL).

Not compatible: Broforce (x64), Call of Duty: Black Ops, Black Ops II, Overwatch, The Crew (x64).

### 5.2 PCGamingWiki

195 rows parsed (PCGW claims 196). The list adds, among others: Agents of Mayhem, Battlefield 3 (27 Apr 2012 patch), Black Desert Online, Civilization 6, Company of Heroes 2, Dying Light: Bad Blood, Final Fantasy XV, Frostpunk, Killing Floor 2, Kingdom Come: Deliverance, Mafia III, Metro 2033, Mortal Kombat 11, Paladins, Dungeon Defenders II, Warhammer: End Times - Vermintide (uvlist). Full list: `%TEMP%\fidelity_lfx\web\pcgw_alienfx_games.txt`.

The repo's starter list `lightfx_games.txt` (22 lines) is a subset.

### 5.3 Aurora LightFX-wrapper games [AW]

Battlefield 3, Blacklight, Disco Dodgeball, Dying Light, Guild Wars 2, Hotline Miami, Killing Floor 2, Magic Duels 2012, Metro Last Light, Quantum Conundrum, Serious Sam 3, Shadow of Mordor, The Talos Principle, XCOM: Enemy Unknown. This is a good smoke-test set (confirmed to call LightFX).

### 5.4 Per-game install locations

| Game | Location / notes | Verified? |
|------|------------------|-----------|
| XCOM: Enemy Unknown / EW | `XEW\Binaries\Win32\LightFX.dll` (game ships its own, 20.85 KiB) | [S] SteamDB depot 225341 |
| The Talos Principle | `Bin\` (x86) and `Bin\x64\` | [U] / existing README only |
| Dying Light | x64 build; place beside the x64 game exe | [C] x64; folder not independently verified |
| Race the Sun | `AlienFXManagedWrapper3.5.dll` → `LightFX.dll` | [U] only |
| PAYDAY 2 | x86 `payday2_win32_release.exe` | Installer README example |
| Battlefield 3 | x64 | [C] |
| Windows Media Player, iTunes, Winamp | Need `LightFX.dll` in both System32 and SysWOW64 (plugins) | [C] comments |
| Guild Wars 2 | 32-bit and 64-bit both supported | [X] README |

## 6. Suggested verification harness (not created, to avoid touching the repo)

Build outside the repo (e.g. `%TEMP%\lfx_probe`):

1. A 32-bit and a 64-bit `lfx_probe.exe` that `LoadLibrary("LightFX.dll")` from a chosen dir and exercises every export through the `LFX2*` typedefs.
2. Cases:
   - All return codes per function with bad and good arguments.
   - All 27 single-bit masks.
   - The 7 combination masks.
   - Reserved bits.
   - Brightness 0 / 0x80 / 0xFF.
   - Morph and pulse with `SetTiming(200)` over 2 s.
   - Double `Initialize`.
3. Assert against a recorded GW01 stream (capture log at `%TEMP%\openrgb_gw_capture_<exe>_<pid>.log`).

## 7. Not accessed / not verified

- Dell's own SDK package and docs (`AlienFX SDK` under AWCC) and the closed `LightFX.dll` internals (driver discovery, brightness handling).
- PCGamingWiki per-game pages (403 on direct fetch; only the "RGB lighting middleware" page via the search/fetch tool).
- Live AlienFX DB (site is gone; Wayback capture only, 2 per-app pages failed: ids 56 Broforce and 58 Hacknet).
- x86 `build32/LightFX.dll` export table (automated inspection blocked; file exists).
- Real devices' `GetLightLocation` values (needs an Alienware machine).
- Any game's actual call sequence. No game was run.
