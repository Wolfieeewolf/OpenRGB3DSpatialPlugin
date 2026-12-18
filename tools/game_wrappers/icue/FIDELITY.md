# Corsair iCUE game integration (CgSDK) - fidelity checklist and gap report

Scope: the **not-yet-built** `icue` wrapper lane. Nothing here is implemented, so the "Our implementation" column is `not built` for almost every row. The purpose is to say, row by row, what a future `CgSDK.x64_2015.dll` shim has to do to be a 1:1 stand-in for Corsair's real game-integration DLL, and where our knowledge is thin.

Report only. No source was edited, nothing was built, no vendor binary is in the repo. Downloads went to `%TEMP%\fidelity_icue` only.

Date of research: 2026-12-16.

## 0. Method and source key

| Tag | Source | How used |
|-----|--------|----------|
| [Z] | Zac-McDonald/iCUE-Custom-Game-Integration (GitHub). README, `CgSDK_Interop`, `Handler`, `StateTracking`, `Handler.cs` error strings, and a copy of `CgSDK.x64_2015.dll` | Read README/headers/C# interop. The DLL copy was inspected only for PE exports, version info, strings and import names. **No disassembly.** |
| [L] | Legion2 CgSDK interop and Open-CUE-service / Open-CUE-CLI pages | Signatures, error enum, "ProfilesConfigurationProblem" |
| [P] | Corsair support / forum posts on the Game SDK folder layout, `priorities.cfg`, profile naming, "Lighting effects" export | Data model |
| [S] | SteamDB depot listing 2221491 (The Division 2) | Confirms the DLL ships in the game |
| [G] | PCGamingWiki "RGB lighting middleware" list (via search/fetch tool result, direct fetch gave 403) | Game list |
| [C] | Corsair "supported games" page | Official game list (35 entries) |
| [R] | RGB.NET (Corsair provider) | Contrast with iCUE SDK |
| [N] | cue-sdk-node | Contrast with legacy CUE SDK |
| [Bin] | Strings/exports/version info of the `CgSDK.x64_2015.dll` copy in [Z] | IPC mechanism and field names only |
| [Repo] | `tools/game_wrappers/icue/README.md` (stub), `common/gw_udp_emit.h/.cpp`, `Documentation/GAME_WRAPPERS.md` | What exists on our side |

Status vocabulary: MATCH / PARTIAL / MISSING (not built) / DIFFERENT / UNKNOWN (official behaviour not established from accessible sources).

## 1. Official facts (what the real thing is)

### 1.1 What CgSDK is

- Corsair's "iCUE for Game Developers" / "Game SDK". The **game does not paint LEDs**. It names **states** and **events**; iCUE (running as a service) looks up a **user-authored or Corsair-authored profile with that name** and plays its lighting effect on all Corsair devices.
- The game integrates by shipping `CgSDK.x64_2015.dll` next to its executable. [Z][S][Bin]
- Observed DLL: file/product version **3.0.165.0**, about **215.7 KiB**, x64 only, signed by Corsair. PDB-path string contains `Corsair SDK Lighting Effects Windows ... CgSDK_x64`. [Bin][S]
- No x86 build was seen in any source. UNKNOWN whether one exists.

### 1.2 Exports (16, all from [Bin])

```
CgSdkClearAllEvents        CgSdkClearAllStates       CgSdkClearState
CgSdkClearStateWithKey     CgSdkGetLastError         CgSdkHideProgressBar
CgSdkPerformProtocolHandshake  CgSdkReleaseControl   CgSdkRequestControl
CgSdkSetEvent              CgSdkSetEventWithKey      CgSdkSetGame
CgSdkSetProgressBarValue   CgSdkSetState             CgSdkSetStateWithKey
CgSdkShowProgressBar
```

A misspelt string `CgSdkPerfromProtocolHandshake` also exists in the binary (not an export; probably a log or error message). [Bin]

### 1.3 Known signatures (cdecl, x64 has a single convention) [Z][L]

```c
bool            CgSdkSetGame(const char* gameName);
bool            CgSdkSetState(const char* stateName);
bool            CgSdkClearState(const char* stateName);
bool            CgSdkClearAllStates(void);
bool            CgSdkSetEvent(const char* eventName);
bool            CgSdkClearAllEvents(void);
bool            CgSdkRequestControl(CorsairAccessMode mode);   // CAM_ExclusiveLightingControl = 0
bool            CgSdkReleaseControl(CorsairAccessMode mode);
CorsairError    CgSdkGetLastError(void);
CorsairProtocolDetails CgSdkPerformProtocolHandshake(void);
// struct { const char* sdkVersion; const char* serverVersion;
//          int sdkProtocolVersion; int serverProtocolVersion; bool breakingChanges; }
```

Not known from any accessible source: signatures of `CgSdkSetStateWithKey`, `CgSdkSetEventWithKey`, `CgSdkClearStateWithKey`, `CgSdkShowProgressBar`, `CgSdkHideProgressBar`, `CgSdkSetProgressBarValue`. The `WithKey` variants presumably take a name plus a key/identifier. The progress-bar trio presumably takes a name or ID and a scalar. **Both are guesses.**

### 1.4 Error enum [Z][L]

| Value | Name |
|-------|------|
| 0 | CE_Success |
| 1 | CE_ServerNotFound |
| 2 | CE_NoControl |
| 3 | CE_ProtocolHandshakeMissing |
| 4 | CE_IncompatibleProtocol |
| 5 | CE_InvalidArguments |
| 6 | unnamed ("something went wrong") in [Z] |
| 7 | MissingPrioritiesFile in [Z] (Open-CUE-service also reports "ProfilesConfigurationProblem") |

### 1.5 IPC (strings only, no disassembly) [Bin]

- Wide string `\\.\pipe\CorsairUtilityEngine\` (the suffix is not visible, UNKNOWN).
- RTTI names: `gamesdk::RpcConnection`, `NamedPipeConnectionChannel`, `BinaryReader`, `BinaryWriter`, `Json*Value`, `PipeInputStream`, `PipeOutputStream`.
- JSON field names: `method`, `params`, `result`, `errorCode`, `serverProtocolVersion`, `serverVersion`, `gameSdkProtocolVersion`, `breakingChanges`, `name`, `key`, `value`, and a `:pid:` token.
- Reading: the DLL is a thin **JSON-RPC client over a named pipe** to the iCUE service (`CorsairUtilityEngine`). All the real work (profile lookup, priority arbitration, rendering) happens in iCUE.
- Consequence: a replacement DLL does **not** need to speak this pipe. It can stand in for the DLL. But if the user keeps real iCUE for their Corsair hardware, the DLL can also *forward* to the original DLL (see section 4).

### 1.6 Behaviour rules [Z][P]

- States persist until `ClearState` / `ClearAllStates`.
- Events are one-shot. The profile must self-terminate (play once or timed) or the event stays visible.
- The highest-priority active state or event wins. iCUE shows **one profile at a time**.
- `CgSdkSetGame` multiple times crashes the real SDK ([Z] observation). The tool-specific game name `"iCUE"` in [Z] releases iCUE and is a tool convention, not a CgSDK feature.
- The protocol handshake is mandatory before use (else CE_ProtocolHandshakeMissing).

### 1.7 `GameSdkEffects` data model [Z][P]

```
...\Corsair\CUE5\GameSDKEffects\<GameName>\          (iCUE 5)
...\Corsair\CUE4\GameSdkEffects\<GameName>\          (iCUE 4)
C:\ProgramData\Corsair\CUE\GameSdkEffects\<GameName>\ (iCUE 3 / early 4)
    priorities.cfg
    <ProfileName>.cueprofile   (one per state/event name)
    version                    (text file containing "1")
```

- `priorities.cfg`: one `Name=Priority` per line, priority an integer 0-255, **unique per game**. The name must equal a profile file name and the name the game passes to `SetState` / `SetEvent`.
- `*.cueprofile`: iCUE profile exported with **"Lighting effects" only** ticked. Profile name is `[A-Za-z_]` only (no digits or spaces, per [P]). The name tag inside the profile (QML-like text near the top, per forum posts) must equal the file name and the `priorities.cfg` key. Internal format otherwise UNKNOWN. We do not parse it.
- iCUE 5: packs download on demand once the game is enabled under Settings > "Software and Games". iCUE 5.14+ has an SDK tab with a "Game SDK" switch and per-app Application Control. [P]

### 1.8 Known per-game effect names

| Game | Names (from [Z][P]) |
|------|---------------------|
| Far Cry 5 | `FC_Bees`, `FC_Day`, `FC_Night`, `FC_Explosion`, `FC_AnimalAttack`, `FC_Fire`, `FC_Water`, `FC_Menu`, `FC_ArcadeCoin` |
| Metro Exodus | `METE_Autumn`, `METE_Desert` (more exist, not enumerated) |

### 1.9 Games shipping CgSDK

- **DLL confirmed shipped**: Far Cry 5, Far Cry New Dawn, Metro Exodus, The Division 2 (SteamDB depot 2221491). [Z][S]
- **Corsair's official list, 35 entries** [C]: Blair Witch, Breakpoint, Chernobylite, The Division 2, Dwerve, Embr, Far Cry 5, Far Cry 6, Far Cry New Dawn, Freshly Frosted, GameDec, Ghostrunner, Grid Force, Inmost, The Medium, Metro Exodus, Midnight Ghost Hunt, Old World, Overloop, PHOGS!, Project Winter, Red Solstice 2, Serial Cleaners, Severed Steel, SIFU, Starmancer, Subnautica: Below Zero, Super Magbot, Sweet Transit, Terra Invicta, Thymesia, Tiny Tina's Wonderlands, Tribes of Midgard, Vesper, Wallpaper Engine.
- **PCGW lists 42 titles** [G]. The extras include iCUE-SDK-only (not CgSDK) titles such as Diablo 3, Homefront: The Revolution, Hyper Scape, Neverwinter, Unreal Tournament 4.
- **Caveat**: only the four titles above were *confirmed* to ship `CgSDK.x64_2015.dll`. The rest of [C] use either CgSDK or the iCUE SDK, unverified.

## 2. Fidelity checklist

"Our implementation" is `not built` unless stated. The only existing artefact is the stub `tools/game_wrappers/icue/README.md`.

| Item | Official behaviour (source) | Our implementation (file:line) | Status | How to verify |
|------|-----------------------------|--------------------------------|--------|---------------|
| C-01 DLL name and bitness | `CgSDK.x64_2015.dll`, x64 only seen, placed beside the game exe (1.1) [Z][S] | not built (`icue/README.md` stub only) | MISSING | `dir` the game folder of FC5/Division 2; check for any `CgSDK.dll` x86 |
| C-02 x86 DLL exists? | No source shows one | not built | UNKNOWN | Search 32-bit CgSDK games on SteamDB depots |
| C-03 Export set | 16 exports (1.2) [Bin] | not built | MISSING | Parse export table of our DLL against the list in 1.2 |
| C-04 Calling convention and decoration | cdecl/x64, undecorated names [Z][Bin] | not built | MISSING | PE export names equal the 1.2 list exactly |
| C-05 `PerformProtocolHandshake` | Returns struct by value (sdk/server version strings, two protocol ints, `breakingChanges`) [Z][L][Bin] | not built | MISSING | Call from a test exe; check `serverProtocolVersion > 0`, `breakingChanges == false` |
| C-06 Struct ABI | Layout 2 pointers + 2 ints + bool, so 32 bytes, returned through a hidden pointer (derived from [Z] header, not checked against the DLL) | not built | UNKNOWN | `static_assert(sizeof==32)`; call real DLL from a probe if user has iCUE |
| C-07 Handshake gate | Calls before handshake yield CE_ProtocolHandshakeMissing [Z] | not built | MISSING | Probe: call `SetState` first and check `GetLastError()==3` |
| C-08 `GetLastError` | Returns `CorsairError` of the last failed call (assumed per-thread) | not built | UNKNOWN | Probe from two threads |
| C-09 Error enum | 0-7 per 1.4 | not built | MISSING | Table-driven unit test |
| C-10 `RequestControl` / `ReleaseControl` | `CAM_ExclusiveLightingControl = 0`; returns bool [Z] | not built | MISSING | Probe; confirm game calls (some games never call it) |
| C-11 `SetGame` | Selects `GameSdkEffects\<name>`; validates `priorities.cfg` (error 7 if missing); calling twice can crash the real SDK [Z] | not built | MISSING | Log which name each target game passes; then test missing-folder behaviour |
| C-12 `SetState` / `ClearState` / `ClearAllStates` | Persistent set; clearing removes [Z][P] | not built | MISSING | Probe sequence; check active set after each call |
| C-13 `SetEvent` / `ClearAllEvents` | One-shot; ends when the profile ends [Z][P] | not built | MISSING | Needs profile duration (see C-20) |
| C-14 `*WithKey` (3 exports) | Signatures and semantics unknown | not built | UNKNOWN | `dumpbin /imports` the game exe only to see which exports it imports; forward the rest (section 4) |
| C-15 Progress bar (3 exports) | Signatures and semantics unknown | not built | UNKNOWN | Same as C-14 |
| C-16 Which exports a game really imports | Unknown per game | not built | UNKNOWN | `dumpbin /imports` on FC5, FCND, Metro Exodus, Division 2 exes (import table only, no disassembly) |
| C-17 Load style | Likely load-time import (missing DLL gives a loader error), not confirmed | not built | UNKNOWN | Remove the DLL from a game copy and observe the error |
| C-18 Pipe protocol | JSON-RPC on `\\.\pipe\CorsairUtilityEngine\...` (1.5) [Bin] | not built (not required for a DLL stand-in) | UNKNOWN | Process Monitor on a game with real iCUE to get the pipe name suffix and message shapes |
| C-19 `priorities.cfg` | `Name=Priority`, 0-255, unique (1.7) [Z][P] | not built | MISSING | Parser unit test using synthetic sample from [Z] |
| C-20 `.cueprofile` | Lighting-effects export; internal format and event durations unknown | not built | UNKNOWN | Export a trivial profile from iCUE, inspect as text (**format knowledge only, no vendor binaries**) |
| C-21 Folder discovery | CUE5 / CUE4 / CUE paths, plus on-demand download (1.7) [P] | not built | MISSING | On a machine with iCUE 5, list `C:\ProgramData\Corsair\CUE5\GameSDKEffects` (**not present on this dev PC; checked**) |
| C-22 Priority arbitration | Highest priority among active states and events wins, one profile at a time [Z][P] | not built | MISSING | Probe: set two states with different priority, check winner |
| C-23 Equal or missing priority | Priorities unique per game; behaviour for a name absent from `priorities.cfg` unknown | not built | UNKNOWN | Probe with real iCUE |
| C-24 Event expiry | Event ends when its profile ends; we do not know profile durations | not built | UNKNOWN | Needs C-20, or a TTL table per game |
| C-25 Event retrigger | Setting a running event again: restart vs ignore, unknown | not built | UNKNOWN | Probe with real iCUE |
| C-26 Thread safety | Unknown whether real DLL is thread-safe | not built | UNKNOWN | Not testable without disassembly; use a mutex |
| C-27 Process exit / unload | Real DLL presumably drops state on `DLL_PROCESS_DETACH` | not built | UNKNOWN | Reuse GW01 end-session (pkt 13) as in `lightfx_shim.cpp:360-373` |
| C-28 GW01 transport | Existing: `GwUdp` emits type 2 (DeviceGrid) and 3 (AmbxAux) frames (`common/gw_udp_emit.h:19-20`) | **SemanticCue type 4** via `EmitSemanticCue` (header 129 B + actives) | MATCH | Heartbeat + winner-change emit from cg_shim |
| C-29 Plugin consumer | `GameWrapperCapture.cpp` / `GameWrapperCaptureEffect3D.cpp` read DeviceGrid frames | Bridge stores `semantic_cue`; synthesizes Keyboard 1×1 wash; **CgCueMap** plays palette/anim/zones on Cue destinations; Cue UI shows winner | MATCH | Chernobylite JSON shipped; more games as catalogues land |
| C-30 Source tag | `lfx:<exe>` style 24-byte field (`gw_udp_emit.cpp:34`); `cg:<exe>` would fit the same scheme | not built | MISSING | 24-byte truncation check (same 19-char limit as the LightFX shim) |
| C-31 Coexistence | Do not run another wrapper for the same game ([Repo] README note) | README only | PARTIAL | Install script refuses if a LightFX/other shim is already in that folder |
| C-32 Real iCUE running | Real DLL needs the iCUE service; a stand-in does not | n/a | UNKNOWN | Document the choice: replace vs forward (section 4) |
| C-33 Installer | The LightFX/Logitech lanes have install scripts; none for iCUE | none | MISSING | Mirror `install_lightfx_shim.ps1` with `.openrgb.bak` backup |
| C-34 Game name catalogue | Names passed to `SetGame` per game unknown beyond [Z] examples | none | UNKNOWN | Probe logs from the four confirmed games |
| C-35 Data licence | `GameSdkEffects` packs are Corsair/studio content | n/a | UNKNOWN | **Never copy packs into the repo**; read installed ones at runtime only |

Counts: MISSING 17, UNKNOWN 17, PARTIAL 1, MATCH 0, DIFFERENT 0 (35 rows).

## 3. Architecture sketch

### 3.1 Shim DLL (`CgSDK.x64_2015.dll`, x64 only to start)

1. Export all 16 names. Implement the 10 known signatures in C. For the 6 unknown ones either:
   - **forward** them to the original DLL with `.def` forwarder entries (`CgSdkSetStateWithKey = CgSDK_orig.CgSdkSetStateWithKey`), which needs no signature knowledge, or
   - stub them as `return true` (they are `bool`-looking in other SDKs; this is a guess).
2. `CgSdkPerformProtocolHandshake`: return `serverProtocolVersion` equal to `sdkProtocolVersion`, `breakingChanges=false`, plausible version strings (static buffers).
3. `CgSdkSetGame`: store the name; load `priorities.cfg` from, in order: plugin-shipped copy, then `C:\ProgramData\Corsair\CUE5\GameSDKEffects\<game>`, `...\CUE4\GameSdkEffects\...`, `...\CUE\GameSdkEffects\...`. Missing file: record error 7 but keep working with an empty table.
4. Session state per process: `activeStates` (name to set-time), `activeEvents` (name to start-time and TTL), `lastError`. One mutex.
5. A winner is `argmax(priority)` over all active names. Event TTL comes from a per-game table (default 1500 ms) until `.cueprofile` parsing is understood.
6. Emit a snapshot whenever the winner or the active set changes, plus a 1 Hz heartbeat.

### 3.2 Wire format

**Shipped:** GW01 frame type **4 SemanticCue** (`GameLightingFormat::SemanticCueHeader` 129 B + up to 16×`SemanticCueActiveEntry` 44 B). Fields: `source[24]`, `game[32]`, `winner[48]`, `winner_kind` / `winner_priority`, `active_count`, `flags` (`HasWash`), wash RGB, then `active[]{name, kind, priority}`. Emitted by `GwUdp::EmitSemanticCue` (immediate SDK push). Plugin ingest synthesizes Keyboard 1×1 from wash RGB so the Cue destination map keeps lighting.

Wash RGB remains a **shim-side hint** for titles without a map. When a `CgCueMap` JSON exists, the plugin owns the look (3.3).

### 3.3 Plugin side — **shipped (Chernobylite)**

- `CgCueMap` JSON per game (ours, not Corsair data): `name -> {palette, zones, animation, duration_ms, loop, brightness}`.
- Loaded by `engines/game/GameWrappers/CgCueMap.*` into `GameWrapperCapture::RenderColor` (iCUE SemanticCue path). Animations: solid / breathe / pulse / flash / strobe / sweep / sparkle; zones: all / edges / bar / center.
- Resource: `:/game_wrappers/cg_cue_maps/<game>.json`; override: `%LOCALAPPDATA%\OpenRGB\cg_cue_maps\<game>.json`.
- Unknown names fall back to shim wash RGB, else a hash-derived palette with priority as brightness.

### 3.4 "Tee" mode (recommended for Corsair owners)

Rename the original to `CgSDK_orig.x64_2015.dll`; our DLL forwards every call to it **and** taps the call for GW01. The user's Corsair hardware keeps its iCUE effects while OpenRGB 3D gets the semantics. Pure replacement mode is for users without iCUE.

## 4. Effect intent

- **States** are ambient context: time of day (`FC_Day` / `FC_Night`), biome (`METE_Autumn`, `METE_Desert`), menu, hazards that persist (`FC_Fire`, `FC_Water`, `FC_Bees`). Target in 3D: slow whole-room ambience, palette shifts, low animation rate.
- **Events** are one-shots: `FC_Explosion`, `FC_AnimalAttack`, `FC_ArcadeCoin`. Target: a short spatial flash or sweep, then restore the underlying state.
- **Priority** encodes importance, not intensity. Use it for arbitration and for ducking ambient layers while an event runs.
- **Progress bar** (unknown semantics): a 0-1 scalar for loads or objectives. Likely a bar along an axis. Treat as UNKNOWN until observed.
- The game never sends positions or colours, so 3D placement (e.g. "explosion from the front") must come from our per-game map, not from the game.

## 5. Difference from the other Corsair APIs

| | CgSDK (this lane) | iCUE SDK | CUE SDK (legacy) | RGB.NET Corsair provider |
|---|---|---|---|---|
| DLL | `CgSDK.x64_2015.dll` | `iCUESDK.x64_2019.dll` | `CUESDK.x64_2015.dll` | wraps iCUE SDK |
| Level | profile / state / event names | device and LED | device and LED | device and LED |
| Game sends | names only | per-LED colours | per-LED colours | per-LED colours |
| Look authored by | Corsair/studio profile in iCUE | the game | the game | the app |
| Priority | per name in `priorities.cfg` (0-255) | layer priority 0-255 (`SetLayerPriority`) | none (exclusive) | via SDK |
| Typical calls | `SetGame`, `SetState`, `SetEvent` | `CorsairConnect`, `GetDevices`, `SetLedColors` | `CorsairSetLedsColorsAsync` | n/a |
| Error enum | CE_Success..7 | CE_NotConnected..CE_NotAllowed (0-7) | CE_* | via SDK |

Consequence: an LED-level shim (like our Logitech work) **does not capture CgSDK games**. A separate lane is required, and what it captures is *intent names*, which is a bigger mapping job than a colour grid.

## 6. Top gaps

1. ~~**No semantic frame or consumer** (C-28, C-29).~~ **Done** — type 4 + `CgCueMap` (Chernobylite). Add maps as other titles are catalogued.
2. **Unknown signatures** for `*WithKey` and the progress bar (C-14, C-15). Mitigated by `.def` forwarders in tee mode, not by guesswork in replace mode.
3. **Event durations unknown** (C-20, C-24). `CgCueMap` `duration_ms` is our stand-in until `.cueprofile` knowledge exists.
4. **Which exports games actually import** is unverified (C-16, C-17). Import-table inspection of the four confirmed titles would shrink the work a lot.
5. **Per-game effect catalogues** exist for only 2 games (1.8). The 35 official titles need names gathered at runtime (iCUE install, probe logs).

## 7. Sources not accessed

- Corsair developer portal ("iCUE for Game Developers", Game SDK docs): not retrieved.
- `.cueprofile` internal format, and the `ProfileAsArgument` / pastebin sample (U4e0Wtyk): not retrieved.
- Pipe-name suffix and RPC schema: strings only, **no disassembly**.
- Signatures of the six `WithKey` / progress-bar exports.
- Any real game's call sequence: **no game was run**. No real iCUE install on the dev PC (`C:\ProgramData\Corsair` absent).
- PCGamingWiki per-game pages: 403 on direct fetch; only the aggregated middleware list via a search tool.
- x86 CgSDK: no evidence either way.
