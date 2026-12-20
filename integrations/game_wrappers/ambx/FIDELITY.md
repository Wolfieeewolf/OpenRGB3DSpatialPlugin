# amBX wrapper — 1:1 fidelity checklist and gap report

Report only. Generated 2026-12-16 against branch `feature/game-wrappers`. No source was edited, nothing was built,
nothing was committed. Vendor material (SDK headers, CHM, effects library, wiki dump) was only read from
`%TEMP%\fidelity_ambx\` and is not in the repo.

Goal: original amBX games behave 1:1 through our runtime replacement, and `.ambx` effect files can later be
re-rendered ("rebooted") in 3D.

## 0. How to read this

**Status:** `MATCH` = behaves as the source says. `PARTIAL` = works for the common case, something differs or is
missing. `MISSING` = not implemented. `DIFFERENT` = implemented, but not as the source says. `UNKNOWN` = no source
or no measurement yet.

**Source tags** used in the "Official / known behaviour" column:

| Tag | Source | Trust |
|---|---|---|
| `[H]` | amBX SDK headers `IamBX*.h`, `amBX_Types.h` (SDK Feb 2009, locally installed) | primary |
| `[D]` | amBX SDK developer docs (`sdk.chm`: core, devs, script, threading, locs_and_heights pages) | primary |
| `[L]` | amBX effects library: all 204 `.amBX_bn` decoded to markup by our own decoder (vocabulary counts) | primary, measured |
| `[W]` | archived amBX wiki (WikiTeam dump 2014-03-24, archive.org `wiki-ambxcom_mediawiki`): "List of compatible games", FAQ, Mods, Embedded amBX | community/official wiki |
| `[P]` | US patents 8,565,905 and 2010/0122156 (amBX UK Ltd) | primary, but describe intent, not shipped code |
| `[M]` | "amBX Explained" issue 1 magazine, press (Worthplaying, GameDeveloper, Trusted Reviews, Clubic, Hartware) | secondary |
| `[RE]` | our own reverse-engineering notes (`README.md`, `Documentation/ambx-*.md`) and Philips engine measurements via `ambx_replay` | measured, not independently verifiable |

**Code abbreviations** (all under `integrations/game_wrappers/` unless noted):
`shim` = `ambx/ambx_shim/ambx_shim.cpp` · `cube` = `ambx/cube/ambx_cube.cpp` / `.h` · `wave` = `ambx/cube/ambx_waveform.h` ·
`engine` = `ambx/cube/ambx_engine.cpp` · `player` = `ambx/player/ambx_player.cpp` · `bn` = `ambx/player/ambx_bn.cpp` ·
`com` = `ambx/ambx_com/ambx_com.cpp` · `devc` = `ambx/device_client/ambx_device_client.cpp` ·
`link` = `ambx/ambx_link/ambx_link.cpp` · `gwudp` = `common/gw_udp_emit.cpp` ·
`plugin` = `engines/game/GameWrappers/GameWrapperCapture.cpp` · `fx3d` = `engines/game/GameWrappers/GameWrapperCaptureEffect3D.cpp`.

Line numbers come from Grep on the working tree at report time (another engineer is editing; they may drift).

## 1. Sources and access

| Source | Result |
|---|---|
| Installed SDK `C:\Program Files (x86)\amBX\amBX SDK (February 2009)\` (headers, `sdk.chm`, release notes, Effect Editor page) | read in full |
| Installed amBX 2.0 CHMs (Control Panel, Illuminate, FXGen, Direct Control scenes) | only used via `Documentation/ambx-ui-study.md`; not re-read |
| 204 effects-library `.amBX_bn` files | decoded to `lib_decoded\*.xml`; vocabulary counted (section 12) |
| amBX wiki via archive.org WikiTeam dump (`ambxcom_mediawiki-20140324-history.xml.7z`, 67 KB) | downloaded to `%TEMP%`, 98 pages read, incl. the 332-title compatible-games list |
| amBX Explained issue 1 (PDF), de.wikipedia, UVList, MobyGames, GameDeveloper, Worthplaying, Trusted Reviews, Clubic, Hartware, patents on Justia / FreePatents, qdot/libambx, amBXLib.Net, NewYanko/amBX, darinhiggins.com | read via search snippets / fetch |
| `developer.ambx.com`, `ambx.com` (live) | not accessible (site gone); no archive copy reachable |
| Wayback Machine through the fetch tool | only one URL pattern worked (`web.archive.org/web/20150709051358/www.ambx.com/wiki/Enhanced_Automatic_Effects`); other pages "no stored copy" |
| `ambx.exsanio.de` (SDK mirror) | HTTP 503 (not needed, SDK is installed locally) |
| PCGamingWiki "amBX" page | does not exist (404 on `AmBX` and `Glossary:AmBX`); only per-game pages (e.g. Overlord 2007: patch 1.4 "includes amBX") |
| en.wikipedia.org "AmBX" | 404; de.wikipedia used |
| UVList full list page (`games-list/ambx`) | timed out; summary page (`groups/info/ambx`) read |
| AmbxLinux / RemoteLight / Aurora | not found as amBX *runtime* emulators. Only USB-protocol drivers exist (libambx, pycyborg, NewYanko/amBX, amBXLib.Net). **No public parser or emulator of the `.ambx` markup or the engine was found**, so our player/engine is, as far as public sources go, the only one |
| `amBX_IPCClient` / engine wire protocol | no public doc; only our RE |

No binary was decompiled or disassembled for this report. Real-runtime facts come from docs, headers and our own
earlier measurements.

## 2. Architecture facts that decide fidelity

1. **Four routes into the wrapper.** (a) C SDK `ambxrt.dll` replacement = `shim` (Supreme Commander, Overlord, Test Tool).
   (b) COM runtime `CamBXCOM` via flat function tables = `com` (HH, RD3, FC2, Zinc/Flash titles, mods).
   (c) Philips engine kept, OpenRGB registers as an amBX device = `devc` (every amBX app, no per-game DLL).
   (d) FXGen/WMP hooks = `ambx/ambx_hooks`, `ambx_soft`, `ambx_mean`. Behaviour is implemented twice: `shim` re-implements
   light/fan/rumble, `engine`+`player` implement scripts. The two routes disagree in places (section 6, 9).
2. **Real design.** Device interfaces "do not directly represent physical devices"; the engine maps interface attributes
   onto devices the user placed by compass + height (`[D] page_core, page_locs_and_heights`). Our design flattens everything
   onto a fixed 3 height layers × 3×3 compass = 27-cell grid (`cube.h:14-19`), sent as GW01 DeviceGrid (Keyboard slot, 9 rows × 3 cols)
   plus an AmbxAux sideband (9 fan, 9 rumble, 9 rumble speed, 9 waveform ids) (`cube:157-208`, `gwudp:115-130`).
   The plugin then maps cells to 3D positions with `SampleAmbxRadar` (`plugin:141-230`).
3. **The wire is instantaneous.** A GW01 frame is "state now". Names, importance, durations, repeats and fades are resolved
   before the wire (`player` → `Frame` → grid). See section 9.

## 3. Entry point and `IamBX` core (`[H]`/`[D]`)

| # | Item | Official / known behaviour | Our implementation | Status | How to verify |
|---|---|---|---|---|---|
| 3.1 | `amBXCreateInterface(ppIamBX, major, minor, appName, appVer, memHandler, usingThreads)` export | single export, cdecl, 7 args `[H IamBX.h:420-431]`; VB/C# P/Invoke confirms (darinhiggins 2010) | `shim:1180-1213` same signature, `.def` exports it | MATCH | `probe_ambx_shim.ps1`; SDK Test Tool |
| 3.2 | Version negotiation | "returns an error if the specified interface version isn't available" (`amBX_VERSION_NOT_FOUND`/`OLD_VERSION`) `[D core]` | major/minor ignored (`shim:1182-1185`), always OK | DIFFERENT (harmless unless a game probes) | call with 99,0 and expect error |
| 3.3 | App name/version | must be unique; engine keys the app's assets by it `[D core]` | logged only (`shim:1192-1200`) | MISSING (no effect on single-app use) | n/a |
| 3.4 | `amBX_MemHandler` | optional malloc/free override `[H]` | ignored (`shim:1186`) | MISSING (fine) | n/a |
| 3.5 | `bUsingThreads` | true = `update()` becomes non-blocking, caller runs `runThread` `[D threading]` | starts an internal 33 ms render thread when true (`shim:1211`) and also on first `createLight` (`shim:947`) regardless | PARTIAL | Threading sample (`page_4a`) |
| 3.6 | `IamBX` vtable order | release, createLight, createFan, createRumble, createMovie, createEvent, setAllEnabled, update, getVersionInfo, runThread, stopThread `[H IamBX.h:130-395]` | `shim:134-145`, table `shim:1164-1176` | MATCH | n/a |
| 3.7 | `release()` | releases device interfaces **but not** events/movies; app must release those `[H IamBX.h:131-133; D core, script]` | frees lights, fans, rumbles, **events and movies** (`shim:894-915`) | DIFFERENT | create event, release engine, release event: must not crash |
| 3.8 | `createLight/Fan/Rumble(loc, height)` | multiple locs/heights OR-ed; interface matches physical devices by loc **and** height; EVERYWHERE/EVERYHEIGHT recommended `[H][D locs]` | stored; light height→layers (`cube:94-113`); fan and rumble **ignore height** (`shim:954`, `shim:974`) | PARTIAL | Test Tool with height set |
| 3.9 | loc/height argument validation | not specified in headers (`OUT_OF_RANGE` exists) | no validation (`shim:930-952`) | UNKNOWN | probe real runtime if available |
| 3.10 | `createEvent(file, size)` | "complete amBX_bn/ck file", data copied `[H][D script]` | `.amBX_bn` via `bn`, plain markup, HH/RD3 containers (`shim:1058-1108`); other binaries accepted but "not played" (`shim:714-719`) | PARTIAL (`ck` unknown) | play one library effect |
| 3.11 | `createMovie` | new engine connection, **starts suspended**, "nothing happens until seek + unsuspend" `[D script]` | starts suspended (`shim:202`) but shares the one engine (no own connection in `shim`; `engine` route has per-conn movies) | PARTIAL | HH intro (engine route) / Test Tool movie |
| 3.12 | `setAllEnabled(false)` | retracts all **device interface** attributes; stops new ones. Used on minimise `[H][D core]` | gates lights, fans, rumbles **and scene players** (`shim:293`, `shim:343,362`) | DIFFERENT (also mutes events/movies) | minimise test with a running movie |
| 3.13 | `update(maxWait)` | sends changed attributes only when delta/interval thresholds exceeded; nothing is sent before `update()`; non-threaded: does the work; threaded: queues `[H][D core]` | emits on every `setCol` immediately (`shim:424-428`), on `update` (`shim:1122-1132`), and every 33 ms (`shim:862-875`); thresholds ignored | DIFFERENT (over-eager; benign visually, changes timing/colour stepping) | log `Light.setCol` vs `update` cadence |
| 3.14 | `getVersionInfo` | returns amBX system version (`ambxrt` 1.0.1 per release notes; installed amBX 2.0.0 per forum guides) | fixed 1.0.0.0 (`shim:1136-1143`) | DIFFERENT (low) | n/a |
| 3.15 | `runThread(type, id)` | called inside the app's own thread; **blocks until `stopThread(id)`** `[H IamBX.h:365-380; D threading]` | `StartRenderThread` then returns immediately (`shim:1147-1152`) | DIFFERENT | threading sample: thread function should stay inside `runThread` |
| 3.16 | `stopThread(id)` | makes `runThread` return; bad id → `amBX_BAD_THREADID` `[H]` | stops our render thread, always OK (`shim:1154-1162`) | PARTIAL | n/a |
| 3.17 | Interface versions `IAMBX_*_VERSION_A/B` = 1.0 | `[H]` | not exposed or checked | UNKNOWN | n/a |

## 4. `amBX_RESULT` codes (`[H amBX_Types.h:143-171]`)

Our `shim` only ever returns `amBX_OK`, `amBX_BAD_ARGS` (null pointers) and `amBX_OUT_OF_MEMORY`.

| Code | Meaning | Ours | Status |
|---|---|---|---|
| `amBX_OK` 0 | success | all calls | MATCH |
| `NO_SPACE` 1 | out of buffer space (e.g. `getRumble` buffer) | `Rumble_GetRumble` truncates silently (`shim:621-632`) | MISSING |
| `ERROR` 2 | generic | not returned | MISSING |
| `NOT_FOUND` 3 | no file/device | not returned | MISSING |
| `VERSION_NOT_FOUND` 4 | version not available | not returned (`shim:1182`) | MISSING |
| `BAD_ARGS` 5 | usually null pointers | null checks only | PARTIAL |
| `OUT_OF_RANGE` 6 | value outside range, defaults used if possible | never returned; colours/intensity clamped silently (`shim:416-418`, `shim:614`), speed not range-checked | MISSING |
| `OUT_OF_MEMORY` 7 | allocation failed | `shim:934-936` | MATCH |
| `NOT_INSTALLED` 8 / `OLD_VERSION` 9 | runtime missing / too old | n/a (we are the runtime) | n/a |
| `ENGINE_LOST` 10 | engine connection down | never (OpenRGB SDK failure is swallowed, `README.md:122`) | MISSING (deliberate) |
| `SENDING_TIMEOUT` 11 | request to send a script timed out | never | MISSING |
| `NOT_THREADED` 12 / `BAD_THREADID` 13 / `THREAD_EXISTS` 14 / `UPDATE_TIMEOUT` 15 / `THREAD_TIMEOUT` 16 | threading errors | never | MISSING |

Verification: games that bail on non-OK results are not known; no title in `AMBX_GAMES.md` has been seen to depend on these.

COM-runtime numeric statuses are separate (`[RE]`, not in the SDK): OK `0x3E8`, `0x7D2` (null out / bad), `0x7D6`
(slot 12), `0x7D9`, `0x7DB` (EntryPoint failures). Implemented at `com:63`, `com:2559`, `com:2899-2961`, `com:3999-4020`;
error text slot `com:2498`. Status: PARTIAL (only the codes seen in the wild).

## 5. Types and enums (`[H amBX_Types.h]`)

| Item | Official | Ours | Status | Verify |
|---|---|---|---|---|
| `amBX_loc` bit values EVERYWHERE=0, N=1, NE=2, E=4, SE=8, S=16, SW=32, W=64, NW=128, C=256 | `[H:187-198]` | `cube.h:22-31` identical | MATCH | n/a |
| `amBX_height` ANY=0, EVERY=1, TOP=2, MIDDLE=4, BOTTOM=8 | `[H:202-208]` | `cube.h:33-37` identical | MATCH | n/a |
| Meaning of loc 0 / EVERYWHERE | interface controls devices at any location `[D locs]` | all 9 compass cells (`cube:67-72`) | MATCH | n/a |
| ANYHEIGHT vs EVERYHEIGHT | EVERY = all heights; ANY = "could control any of the above" `[D locs]` | both → all 3 layers (`cube:100`) | UNKNOWN (semantic difference not measured) | Test Tool ANY vs EVERY with devices at different heights |
| Height reference | "relative to the user's **seated head height**: bottom below, middle at, top above" `[D locs]` | our layers = Top/Middle/Bottom rows of the grid; the plugin maps them to **absolute** room height (`plugin:170-178`) | DIFFERENT (plugin side) | place a light above/below the seat anchor |
| `amBX_state` ENABLED=0, DISABLED=1, ENABLING=2, DISABLING=3 | `[H:178-184]`; ENABLING/DISABLING until next `update()` | only 0/1, flips instantly (`shim:472-478`, no pending state) | PARTIAL | `getEnabled` after `setEnabled` before `update` |
| `amBX_Thread_Type` (`amBX_Ambient_Update`=0) | `[H:212]` | ignored (`shim:1147`) | PARTIAL | n/a |
| `amBX_time` = int64 ms; `amBX_bool` = int8; `amBX_float` = float; `amBX_file` = char | `[H:69-87]` | `std::int64_t fade_ms` (`shim:83`), `amBX_bool` | MATCH | n/a |

## 6. `IamBX_Light`

| # | Method | Official behaviour | Ours | Status | Verify |
|---|---|---|---|---|---|
| 6.1 | vtable order | release, setCol, getCol, setFadeTime, getFadeTime, getLocation, setEnabled, getEnabled, setUpdateProperties, getUpdateProperties `[H IamBX_Light.h]` | `shim:80-89`, `shim:507-517` | MATCH | n/a |
| 6.2 | `setCol(r,g,b)` | **target** colour in 0.0–1.0; engine fades toward it at the fade time; sent only at `update()` `[H]` | clamps to 0–1 (`shim:416-418`), applies **instantly** to the grid (`shim:424-428`, `shim:337`) | DIFFERENT (no fade) | Test Tool: set fade 2 s then change colour |
| 6.3 | `getCol` | returns last set target `[H]` | `shim:435-443` | MATCH | n/a |
| 6.4 | `setFadeTime(ms)` / `getFadeTime` | transition time to the target when `setCol` is called `[H]` | stored and returned only (`shim:445-459`); **not applied** in `EmitGridLocked` (`shim:312-337`) | DIFFERENT. The COM/engine route does honour fades (`engine:~100-130`, `devc:177-214`; "Live SetFade → engine blend done", `ambx-surface.md:181`) | Supreme Commander / Overlord (C SDK route) light fades |
| 6.5 | `getLocation` | returns the loc mask, may be OR-ed `[H]` | `shim:461-467` | MATCH | n/a |
| 6.6 | `setEnabled(false)` | turns the light off by retracting its experience, effective after next `update()` `[H]` | state flag, light skipped in emit (`shim:313`) | PARTIAL (instant, no ENABLING/DISABLING) | n/a |
| 6.7 | `getEnabled` | ENABLED / DISABLED / ENABLING / DISABLING `[H]` | only 0/1 | PARTIAL | see 5 |
| 6.8 | `setUpdateProperties(interval, delta)` | defaults 100 ms, 0.02; updates below delta/interval not sent `[H]` | stored/returned (`shim:490-505`), **not used** | DIFFERENT (stored only) | n/a |
| 6.9 | Overlapping light interfaces | engine resolves by its rules; two devices in one location receive identical values `[P 8,565,905]` | average of all lights covering a cell (`shim:309-336`) | UNKNOWN (real arbitration of direct interfaces not measured) | two interfaces, overlapping loc, different colours, vs Philips engine |
| 6.10 | Direct light vs playing event/movie | engine arbitrates by level/importance of the app's experiences | in `shim` a direct light beats scene objects unless the scene has a higher rank than `DirectLightRank()` (`shim:331-336`); in `engine` the live overlay is kept strictly **below** (`engine:136-146`) | DIFFERENT between routes, truth UNKNOWN | event playing + `setCol` on the same loc, compare with Philips |
| 6.11 | Colour space | float 0–1 per channel | converted to 8-bit, `x*255+0.5` (`cube:50-56`); no gamma | MATCH (wire is 8-bit) | n/a |

## 7. `IamBX_Fan`

| # | Method | Official | Ours | Status | Verify |
|---|---|---|---|---|---|
| 7.1 | vtable order | release, setIntensity, getIntensity, getLocation, getEnabled, setEnabled, setUpdateProperties, getUpdateProperties `[H IamBX_Fan.h:89-195]` | `shim:94-101`, `shim:587-595` | MATCH | n/a |
| 7.2 | `setIntensity` | 0.0–1.0 `[H]`; hardware up to ~5000 RPM, variable speed `[M]` | clamp, stored (`shim:531-541`), merged as max-wins per compass cell (`shim:343-358`) | MATCH (data), see 7.5 | Defender / TOCA RD3 |
| 7.3 | fade for fans | none in header (no fade call); engine ramps hardware | instant | UNKNOWN | measure on Philips engine |
| 7.4 | update properties | defaults 100 ms, 0.04 (`[D]` default table) | stub returns 10 ms / 0.01 and ignores sets (`shim:573-583`) | DIFFERENT (values differ, stored nowhere) | `getUpdateProperties` |
| 7.5 | Fan has no OpenRGB device | n/a | wire carries 9 fan floats; **plugin only prints them in a status line** (`fx3d:1734-1766`) | MISSING (no 3D effect) | section 9, 11 |
| 7.6 | height | fan targets devices by loc **and** height `[D]` | height ignored (`shim:954`) | PARTIAL | n/a |

## 8. `IamBX_Rumble` and waveforms

| # | Item | Official | Ours | Status | Verify |
|---|---|---|---|---|---|
| 8.1 | vtable order | release, setRumble, getRumble, getLocation, getEnabled, setEnabled, setUpdateProperties, getUpdateProperties `[H IamBX_Rumble.h:100-240]` | `shim:106-113`, `shim:677-685` | MATCH | n/a |
| 8.2 | `setRumble(name, speed, intensity)` | speed range **0.1–10.0**, intensity 0.0–1.0; changing the name always triggers an update `[H]` | speed stored raw (`shim:614`); intensity clamped. **On the wire speed is clamped to 0..1** (`shim:376`, `cube:182-185` (the player passes speed through unclamped, `player:1235`)) | DIFFERENT. Measured in the effects library: speed 0.1–9.9, so any speed ≥ 1 saturates | HH/RD3 `amBX_road ... 08.30`, `devc:34` |
| 8.3 | Waveform names (11): `amBX_boing, crash, engine, explosion, hit, quake, rattle, road, shot, thud, thunder` | `[H:107-119]`; library usage counts thud 37, hit 31, road 23, quake 11, shot 11, explosion 5, thunder 3, engine 3, crash 2, rattle 2, boing 1 `[L]` | `wave:13-24` ids: Hit, Thud, Explosion, Shot, Road, **Soft, Hard** (not SDK names), Other=255. `quake, thunder, engine, crash, rattle, boing` all become `Other` (`wave:64-65`) | DIFFERENT (6 of 11 names collapse; 2 invented names) | library effects using quake/thunder/engine |
| 8.4 | Rumble hardware model | wrist rumbler with two motors, variable rotation speed `[M]` | one scalar intensity + one speed per cell | PARTIAL | n/a |
| 8.5 | `getRumble(maxLen, buf, &len, &speed, &intensity)` | copies name | `shim:621-637`; no `NO_SPACE` | PARTIAL | n/a |
| 8.6 | update properties | defaults 250 ms, speed delta 0.3, intensity delta 0.05 `[H][D]` | stub 10 ms / 0.01 (`shim:662-673`) | DIFFERENT | n/a |
| 8.7 | `<amBX_rumbler>` 4th token (loop) | `"wave intensity speed loop"` `[RE devc:34]`, library values e.g. `amBX_thud 100 0.1 ...` `[L]` | token ignored (`player:722-727`) | MISSING | library effects with loop 0 vs 1 |
| 8.8 | Rumble to OpenRGB | n/a | plugin shows % and name in status only | MISSING | section 11 |

## 9. `IamBX_Event` and `IamBX_Movie`

| # | Item | Official | Ours | Status | Verify |
|---|---|---|---|---|---|
| 9.1 | Event vtable play, stop, release | `[H IamBX_Event.h:93-114]` | `shim:118-120`, `shim:758` | MATCH | n/a |
| 9.2 | Event kinds: one-shot (plays to end) and on/off (until `stop`) | `[D script]` | both come from markup durations/`repeat 0`; `Event_Stop` retracts only experiences this event started (`shim:732-743`) | MATCH | Defender fire-bullet vs looping effect |
| 9.3 | `stop()` must be called even for finished events (engine cleanup) | `[D script]` | harmless if missing | MATCH | n/a |
| 9.4 | `release()` sends the **retract** section to the engine | `[H IamBX_Event.h:108-113]` | `Event_Release` deletes only (`shim:746-752`), no retract | DIFFERENT | play looping event, release without stop |
| 9.5 | All events share one engine connection | `[D script]` | one `event_player` per engine (`shim:223`) | MATCH | n/a |
| 9.6 | Movie suspend | "all the movie's information is removed from the engine, effects disappear; **time continues**" `[D script]` | suspended movies **still render their effects** (`shim:254-266`, no suspend check) and **time stops** (`shim:248-249`) | DIFFERENT | movie: create (suspended) → expect no light; suspend mid-play → effects vanish |
| 9.7 | Movie freeze | "pauses time, effects stay in place" `[D script]` | time stops, effects stay (`shim:248`) | MATCH | n/a |
| 9.8 | Movie seek | forward or back; engine ignores seeks within 0.2 s of the last seek; call at most a few times per second `[H IamBX_Movie.h:133-139][D]` | exact seek, no threshold (`shim:824-841`); backward seek restarts the scene. The `engine` route has `SeekMovie(ms, threshold)` (`engine:580-604`) | PARTIAL | HH intro (backward step replays objects) |
| 9.9 | Movie has its own engine connection | needed for pause/seek `[D]` | `engine`: per-conn `movies_` (`engine:~470-520`); `shim`: no | PARTIAL | n/a |
| 9.10 | Minimise protocol (freeze + suspend + `setAllEnabled(0)` + `update`) | `[D core, script]` | all three APIs exist; see 3.12, 9.6 | PARTIAL | n/a |
| 9.11 | Movie created before first light: starts at t=0 | movie begins suspended `[D]` | `clock_mark = Now()` at create (`shim:1042`) and renders at once | DIFFERENT (see 9.6) | n/a |
| 9.12 | `getFrozen/getSuspended` | `[H]` | `shim:793-822` | MATCH | n/a |

## 10. COM runtime (`CamBXCOM`, flat tables) — `[RE]`, no public documentation exists

| # | Item | Known behaviour | Ours | Status | Verify |
|---|---|---|---|---|---|
| 10.1 | CLSID `{8C779023-BD0E-43A0-A876-C4A54E0A7D5C}`, IamBXCOM IID `{2FEBF6A6-9B56-488B-8D2A-35848DD4AC92}` | `README.md` RE section | `com:4`, `com:56-61`, registry `com:4145` | MATCH (as observed) | `probe_ambx_shim.ps1`, HH boot |
| 10.2 | `amBX_EntryPoint(0x01010100)` returns Core/App/Engine flat tables | `[RE]` | `com:3973-4030`, failure statuses `com:3999`, `com:4020` | MATCH | n/a |
| 10.3 | `ApplicationClient1::ConnectEngine(self,p1,p2,p3,out,timeout)`; null `out` → 2002 | `[RE ambx-hh-handover.md]` | `com:2548-2559` | MATCH | HH |
| 10.4 | `EngineClient::Send` carries markup; slots 5/6/8–11 are movie control; slot 12 → `0x7D6` | `[RE]` | `com:2889-2961`, movie slots `com:2440-2540` | PARTIAL (slots 3–11 of the HH layout "unknown, logged, return OK", `ambx-hh-handover.md:84`) | run HH with log |
| 10.5 | Each `ConnectEngine` is its own connection (HH opens one for the movie) | `[RE]` | `com:1992-` | MATCH | n/a |
| 10.6 | Events interface in HH is never opened (HH sends only `.retr` while playing) | `[RE]` | noted | n/a | n/a |
| 10.7 | Zinc/Flash extension `amBXLink` `FunctionOne..Nine`, `SendScript`, `Setup`, `SetLight/SetFan/SetFade/SetRumble` | `[RE]` | `com:3343-3483` (hook ABI `float`), `link:192-227` (`double`) | PARTIAL. **ABI mismatch to check:** `link` takes `double r,g,b` while `com`'s `Hook_Ext_FunctionSix` takes `float` | amOEBA, Defender live colour |
| 10.8 | Stock Philips COM kept as fallback (proxy forward) | `[RE]` | `com:77`, `com:223`, `Proxy_*` `com:1837-1969` | MATCH | n/a |
| 10.9 | Device model: nine compass units, each light + fan + rumbler, registered with the Philips engine | `[RE devc:3-36]` | `devc` | PARTIAL: device attributes `Position / Enabled / Suspended / ScalingFactor` (record type `0x8000`) not handled; **no height**; record type 4 "not seen yet" | `ambx_device_client --log` |
| 10.10 | amBX Test Tool ("Virtual amBX") as the oracle | SDK 2009 | README step 5 (patched copy) | MATCH (tooling) | `Launch_amBX_TestTool.cmd` |

## 11. Script (markup) language — `.ambx`, `<amBX>` markup, `.amBX_bn` payload

The language is **not documented** by the SDK ("requires knowledge of amBX files and how to author them", `[D script]`).
Patent 2010/0122156 only confirms the idea of fragments added to / removed from a pool and conditional output.
Patent 8,565,905 confirms assets are XML, are *per device type* (RGB light takes three percentages), a "state" names an asset,
each device has one location, and two devices in one location get the same values. Everything below is therefore measured from
the 204-file effects library `[L]` and Philips engine measurements `[RE]`.

| # | Element | What real scripts do | Ours | Status | Verify |
|---|---|---|---|---|---|
| 11.1 | `<media>` / `<fragment>` / `<asset>` (type, value, state names, name) | library: 612 media, 444 assets | `player:679-748` | MATCH | `ambx_play` on library: 204/204 play (`ambx-surface.md:199-203`) |
| 11.2 | `amBX_rgb_light` value `"r g b"` 0–100 | 475 uses | `player:707-713` | MATCH | n/a |
| 11.3 | `amBX_fan` 0–100 | 37 uses | `player:714-719` | MATCH | n/a |
| 11.4 | `amBX_rumbler` `"wave intensity speed loop"` | 129 uses, intensity 2–100, speed 0.1–9.9 | wave+intensity+speed parsed (`player:720-727`), loop dropped; speed later clamped (see 8.2) | PARTIAL | n/a |
| 11.5 | Other asset types (`amBX_G_Force` seen in game scripts) | seen in the wild | skipped (`player:729-731`) | MISSING (nothing to drive) | grep game scripts |
| 11.6 | `<effect>` `amBX_fade` + `<parameter>` time | only effect type; 197 uses, always paired with objects | `player:696-706` | MATCH | n/a |
| 11.7 | Time syntax `+HH:MM:SS.ff`, plain seconds, `after/before` | `devc:190` | `player:186-` | MATCH | n/a |
| 11.8 | `<experience>` with `<level>` and `<exclusive>`, fragments | **absent from the library**, used by games (HH `BiAHH`) | level names `low/background/normal/high/urgent/critical` guessed (`player:308-317`), exclusive silences only the next lower level (`player:1035-1062`) | PARTIAL. Level vocabulary is UNKNOWN; rank = `level*8+importance` (`player:338-341`) | HH capture vs replay |
| 11.9 | `<object>`: state(s), location(s), start_time, end_time, duration, importance | library 599 objects; importance values: medium 295, max 95, high 83, very_high 39, low 38, very_low 32, min 11, normal 4 | `player:777-835`; `normal` falls to medium (`player:334`) | MATCH | n/a |
| 11.10 | Location words: `n ne e se s sw w nw c`, `everywhere`; counts: everywhere 281, n 75, `ne nw` 29, `n ne nw` 24, … | `[L]` | `player:222-266`; spread rank (fewer names beat "everywhere" beats ≥3 names) is measured | MATCH | n/a |
| 11.11 | `<height>` inside `<location>` (Philips form) | none in library; present in HH | `player:270-303`; no height → all 3 layers (or `OPENRGB_AMBX_MARKUP_HEIGHT`, `cube:210-232`) | PARTIAL (vocabulary guessed: `top/high/upper`, `bottom/low/floor`) | HH heights |
| 11.12 | `<when>` conditions (after/before time, location, height, states), several holds add locations | HH | `player:757-775`, `player:960` | MATCH (measured) | HH loading screen |
| 11.13 | `<repeat><count>N<gap>t</gap></count></repeat>` (0 = until retracted) | `[RE]` | `player:811-822` | MATCH | n/a |
| 11.14 | `<at_end><retract>…` | `[RE]` | `player:823-828`, `player:892-906` | MATCH | n/a |
| 11.15 | standalone `<retract>`; device keeps its value ("stale") until location is next driven | `[RE]` | `player:602-611`, `player:880-883` | MATCH (measured) | `.retr` in HH |
| 11.16 | Nested `<object>` | 3 in HH | treated as siblings (`player:829-833`) | PARTIAL | n/a |
| 11.17 | Arbitration: rank, narrower location wins, holder keeps cell, fade starts from current value, per-device fades | measured vs `amBX_Service` | `player:1117-1135`, `player:1178-1225` | PARTIAL. Replay vs Philips engine is **87–98 %** (`ambx-hh-handover.md`, `ambx_compare.py`), not 100 % | `ambx_replay` + `ambx_compare.py` per game |
| 11.18 | Same state name defined twice, `RemoveMedia` replaces fragment | `[RE]` | `player:685-689` | MATCH | n/a |
| 11.19 | Unknown tags/attributes | unknown | silently ignored | UNKNOWN | fuzz with game scripts |
| 11.20 | Writing/authoring `.ambx` | amBX Effect Editor / Creator existed | not possible (no writer) | MISSING (needed for modding) | n/a |

## 12. Containers and files

| # | Format | Known | Ours | Status | Verify |
|---|---|---|---|---|---|
| 12.1 | `.amBX_bn`: 32-byte header (`04 03 02 01`), script length at +28, XOR key `ambxsdk` (period 7), several chunks | `[RE]` | `bn:15-100` | MATCH (204/204 decode) | `ambx_play` over library |
| 12.2 | `type=2` trailer = Effect Editor project copy (BE u32 type, effect name, keyframe/channel payload) | verdict 2026-12-16 | skipped (`bn:89`), logged | MATCH for playback; **PARTIAL for modding** (editor keyframes/doubles not parsed, no writer) | n/a |
| 12.3 | `.amBX_ck` ("amBX_bn/ck" in `IamBX.h:289`) | unknown | not handled | UNKNOWN | find a ck file |
| 12.4 | Plain XML markup (Zinc/Flash `SendScript`, FC2) | `[RE]` | `player:519` `LooksLikeMarkup` | MATCH | n/a |
| 12.5 | HH scrambled `.ambx` | key table lives in the user's `biahh.exe` | `ambx_hh.cpp`, runtime table only | PARTIAL (needs the user's exe) | HH |
| 12.6 | RD3 `JPAK` | `[RE]` | `ambx_jpak.cpp` | PARTIAL | RD3 |
| 12.7 | OneShot `CHAPTER1.AMBX` XOR key `"amBX"` | `[RE]` | `ambx_xor.cpp` | MATCH | OneShot Viewer |
| 12.8 | amBX Creator "Windows event" effect packs, Control Panel profiles (FXGen automatic / "enhanced automatic" profiles) | amBX 2.0 | no loader | MISSING | n/a |

## 13. Cross-application behaviour and ecosystem

| # | Item | Known | Ours | Status | Verify |
|---|---|---|---|---|---|
| 13.1 | One engine arbitrates all apps (game + FXGen + Illuminate + DirectControl) | `[D core]` ("system-wide amBX engine") | each of our processes pushes its own GW01 frames with source `amBX:<exe>` (`cube:25-38`); no arbitration between processes inside the wrapper (the `devc` route inherits Philips' arbitration) | UNKNOWN (`shim`/`com` routes), MATCH (`devc` route) | run two sources at once |
| 13.2 | User device placement (compass + height), enable/disable, intensity | Direct Control `[W][M]` | none; 3D placement in plugin (`AmbxPin`, `plugin:705-790`) replaces it | PARTIAL (by design) | n/a |
| 13.3 | Device loss: "if a device is removed, its contribution transfers to other devices" | `[W FAQ]` | n/a (cube always complete) | MATCH (trivially) | n/a |
| 13.4 | FXGen "automatic" lighting (screen mean colour, 290 titles) | `[W]` | `ambx_mean`, `FxMeanColor.cpp`, `ambx_soft` | PARTIAL | `AMBX_GAMES.md` FXGen list |
| 13.5 | 14 "Enhanced Automatic" profiles (game-specific hooks that add fan/rumble) | `[W]` | none | MISSING | Crysis, CoD4, AC, R6V2, Oblivion |
| 13.6 | WMP/VLC/MPC plugins | `[W]` | `ambx_hooks/amBXEngineWMP.cpp` | PARTIAL | WMP |
| 13.7 | `amBX_IPCClient` path emitting GW01 | open gap 6 in `ambx-surface.md:184` | stub-only (`amBX_IPCClient.cpp`) | MISSING | n/a |

## 14. Wire (GW01) and plugin

| # | Item | Ours | Status | Verify |
|---|---|---|---|---|
| 14.1 | DeviceGrid 9×3 in the Keyboard slot = 3 height layers × (NW N NE / W C E / SW S SE) | `cube.h:14-19`, `cube:157-163` | MATCH | plugin shows "amBX cube 9×3" (`fx3d:1730`) |
| 14.2 | AmbxAux: 9 × (fan, rumble, speed)×255 then 9 waveform ids | `gwudp:115-130`, `GameLightingFormat.h:19` | PARTIAL (speed clamp, waveform ids, see 8.2/8.3) | `gw_sdk_tap.py` |
| 14.3 | Plugin radar: 8 wedges + centre + 3 height bands, blend bands, off-centre seat normalised to walls | `plugin:132-230` | PARTIAL | place lights around the seat anchor |
| 14.4 | Height bands from absolute room height (0.25–0.42 / 0.58–0.75 smoothstep) | `plugin:170-178` | DIFFERENT from "relative to seated head" `[D]` | move anchor up/down |
| 14.5 | Fan / rumble in 3D | status text only (`fx3d:1734-1766`) | MISSING | n/a |
| 14.6 | Wave names in status | ids 1–7 only (`fx3d:1752-1761`) | PARTIAL | n/a |
| 14.7 | Source name "amBX:<exe>" | `cube:25-38` | MATCH | n/a |

## 15. Status totals

124 scored rows in sections 3-14 (rows marked "n/a" are not counted):

| Status | Count |
|---|---|
| MATCH | 46 |
| PARTIAL | 32 |
| DIFFERENT | 19 |
| MISSING | 19 |
| UNKNOWN | 8 |

Where the 19 DIFFERENT rows cluster: C-SDK shim lifecycle and update semantics (section 3), light fade/update properties (6), rumble speed and
waveform vocabulary (8), movie suspend/seek (9), plugin height reference (14). Most MATCH rows are the script grammar (11), the enums (5)
and the vtable layouts, which were measured or copied from the SDK headers.

## 16. amBX-supported games

Source `[W]` "List of compatible games" (332 titles: 21 embedded, 14 enhanced automatic, 7 mod, 290 automatic), plus `[M]`.
"Repo status" is from `Documentation/AMBX_GAMES.md` (tested / should work / unknown).

### Native ("Embedded amBX") — script + fan + rumble unless noted

| Title | Effects `[W]` | Route | Repo status | Notes for testing |
|---|---|---|---|---|
| amBX Defender | L F R | Zinc/Flash `amBXLink` | tested | **best small test**: free, amBX's own, lights flash on fire, fans+rumble on explosion `[W]` |
| amOEBA | L F R | Zinc/Flash | tested | goal-wall colour options, flash heavy |
| Brothers in Arms: Hell's Highway (BiA HH) | L F R | COM, scrambled `.ambx` | tested | richest script: levels, exclusive, `<when>`, heights. Directional danger lights, tyre/track rumble, weapon recoil, wind from movement/explosions `[M Worthplaying]` |
| TOCA Race Driver 3 (RD3) | L F R | COM, JPAK | tested | fans scale with speed, rumble road, grey/lightning weather, red start lights `[M]` |
| Far Cry 2 | L F R | COM, Lua | tested | fire, storm, day/night cycle |
| Overlord (patch 1.4, Dec 2007), Overlord: Raising Hell | L F R | C SDK (engine route tested) | tested | `amBX_hit` rumble, fades. **Overlord II has no amBX support in any source found** |
| Supreme Commander (patch 1.1.3280) | L F R | C SDK (engine route tested) | tested | game may crash in XACT, not amBX |
| Broken Sword: The Angel of Death | L F R | native | unknown | first amBX game (Sep 2006); fading light, fans `[M]` |
| DEFCON | **L only** `[W]` | native | unknown | blue map, red flashes for sub attacks, yellow/white DEFCON levels `[M]` |
| Clive Barker's Jericho | L F R | patch | unknown | |
| Multiwinia | L F R | native | unknown | (Darwinia is "Automatic" on the wiki though the magazine calls it scripted) |
| Legendary | L F R | native | unknown | |
| Operation Flashpoint: Dragon Rising | L F R | native | unknown | |
| Turning Point: Fall of Liberty | L F R | native | unknown | |
| Tom Clancy's Endwar, H.A.W.X. | L F R | native | unknown | |
| Age of Conan | L F R | native | unknown | |
| Ship Simulator 2008 (+ New Horizons), Project Torque | L F R | native | unknown | |
| Rail Simulator | `[M]` says scripted, `[W]` lists it Automatic | | unknown | classification conflict |
| Velvet Assassin, Second Life, Darwinia | announced `[M]` | | not listed in `[W]` as embedded | |

### Enhanced Automatic (FXGen profile + extra effects)

Assassin's Creed (L F R), Call of Duty 4 (L F R), Command & Conquer 3 Tiberium Wars and Red Alert 3, Crysis, The Elder Scrolls IV: Oblivion,
Lost Planet: Extreme Condition, Medal of Honor: Airborne, Need for Speed: Carbon and ProStreet, Stranglehold, Tom Clancy's Rainbow Six: Vegas 2
(all L F R); Guitar Hero III (L F); Grand Theft Auto IV (L). The extra effects are inside Philips' per-game plugins, not scripts we can read.

### Mods (official amBX mods, game DLL creates the COM object)

Doom 3, Doom 3: Resurrection of Evil, Enemy Territory: Quake Wars, Far Cry (1), Quake 4, Unreal Tournament 2004, Unreal Tournament 99 (all L F R).
Good COM-route tests: Far Cry, Doom 3, ETQW (repo: "should work").

### Automatic only (lights only)

F.E.A.R. and F.E.A.R. 2 (L), Mass Effect and Mass Effect 2 (L; `AMBX_GAMES.md` filing Mass Effect with native amBX games should be checked, the wiki and Trusted Reviews say FXGen), Left 4 Dead 1/2, Half-Life 2 family, Halo 1/2, Fallout 3, Battlefield 1942/2/2142/3, Batman Arkham Asylum/City, etc.
**Gears of War is not on the wiki list** (not found in any source). **Lost Planet** is "Enhanced Automatic" with fan and rumble.

### Recommended test order (cheap to hard)

1. SDK Virtual amBX Test Tool + library effects (`ambx_play`) — every API, no game needed.
2. amBX Defender, amOEBA — lights + fan + rumble, tiny.
3. TOCA Race Driver 3 — fan/rumble speed ramp (exposes speed and waveform gaps).
4. Supreme Commander, Overlord — C SDK (`shim`), fades and direct lights (exposes 6.2/6.4).
5. HH, FC2 — heights, levels, exclusive, `<when>`.
6. Mods (Far Cry / Doom 3 / ETQW) — COM route in a game engine.
7. FXGen titles (Crysis, CoD4, AC, R6V2) — only after the soft path is trusted.

## 17. Effect intent — what a 3D remix could re-render, and what we flatten

What `.ambx` scripts and COM calls actually carry:

| Intent | Where it lives | Survives to the plugin today? |
|---|---|---|
| Direction of event (hit from the left, explosion north-east) | compass `<location>` words, one or more per object | partially: collapses to nine cells, then back to a seat-centred wedge |
| Height (above / at / below the player) | `<height>`, `createLight` height | partially: three layers, absolute height in plugin (14.4) |
| Colour per light (r g b 0–100) | `amBX_rgb_light` | yes (8-bit) |
| Fade shape and time | `amBX_fade` `<parameter>`; `setFadeTime` | **no**, applied before the wire (player/engine); direct-API fades not applied at all on the `shim` route |
| Duration, repeat count, gap, end retract | `<duration>`, `<repeat>`, `<at_end>` | no, resolved into instantaneous frames |
| Importance / level / exclusive (what wins when effects overlap) | `<importance>` `min…max`, `<level>`, `<exclusive>` | no, rank is used only inside the player |
| State name (semantic label: "explosion", "danger", "hit", "bullet_impact") | `<state>` words, experience/media/fragment names ("Defender_Firebullet", "BiAHH") | no; lost, only logged |
| Wind (fan %) | `amBX_fan`, location | wire yes (9 floats), plugin status text only |
| Rumble (waveform, intensity, speed 0.1–10, loop) | `amBX_rumbler` | wire partial (6 waveform names → Other, speed clamped, loop lost) |
| Theme/mood (long ambient fragments vs short events) | experience level + duration | no |
| Cutscene timeline (movies) | `createMovie`/seek, script durations | no; only the current frame |
| Device inventory and user placement | Direct Control | no (replaced by 3D placement) |
| "Effect-based" high-level scripts (2-D colour distribution on a view, translated per installation) | patent 8,565,905 describes it as a future direction | not in shipped scripts |

What our pipeline flattens, in order: (1) markup → resolved per-cell colour at one instant (`player` → `Frame`), (2) 27 cells with no time axis,
(3) Aux 9 floats + a wave id, (4) plugin radar blend. A remix that wants the 3D version of "explosion NE, high importance, 0.5 s fade, rumble thud 0.8"
needs the pre-flatten data. Two practical routes: keep the `player` as a library inside the plugin and feed it the `.ambx` directly (offline "reboot"), or
add a side channel (experience/object names, rank, remaining time) next to the grid. Neither exists today.

The Effect Editor trailer (`type=2`) holds the editor's own project copy (colour doubles, names), so a round-trip writer for `.amBX_bn` is possible
but not implemented (11.20, 12.2).

## 18. Prioritized top-10 gap report

Ranked by effect on "originals work 1:1" first, then "remixable".

| # | Gap | Evidence | Effect | Suggested fix (not done) |
|---|---|---|---|---|
| 1 | **Rumble speed is clamped to 0..1** end-to-end | `cube:182-185`, `shim:376`; SDK 0.1–10 `[H]`, library up to 9.9 `[L]`, `devc:34` live `08.30` | every speed ≥ 1 reads as 1.0; engine/road rumble loses its speed curve | extend AmbxAux speed encoding (e.g. `speed/10`), update plugin read side together (wire is "frozen", needs a version bump) |
| 2 | **Waveform vocabulary** is 7 ids with 2 invented names | `wave:13-24,52-66` vs 11 SDK names `[H:107-119]` | quake, thunder, engine, crash, rattle, boing all show as "other" | add the missing 6 ids (append-only per `wave:12`), drop `soft/hard` or alias |
| 3 | **Light fade and update properties ignored** on the C-SDK route | `shim:445-451`, `shim:490-497`, `EmitGridLocked` `shim:312-337` | colours snap; Supreme Commander/Overlord/Test Tool differ from the Philips engine (which fades) | apply `fade_ms` per light with the `engine`'s fade code; honour interval/delta or document as intentionally off |
| 4 | **Movie suspend/seek semantics (shim route)** | `shim:245-266`, `shim:824-841`, SDK `[D script]`, `[H Movie.h:133-139]` | suspended movie still lights the room and a new movie shows t=0 immediately; no 0.2 s seek threshold | skip suspended movies in `RenderPlayersLocked`, keep time advancing while suspended, add threshold |
| 5 | **Fan and rumble have no 3D output** | `fx3d:1734-1766` status text only | the amBX effect that most games lean on (wind, recoil) is invisible in OpenRGB | decide a mapping (fan = brightness/colour breathing on fan devices, rumble = pulse), plus per-device capability pins like `AmbxPin` |
| 6 | **Height reference and placement model** | SDK: heights relative to seated head `[D]`; plugin uses absolute room height (`plugin:170-178`) | lights above/below the seat can fall into the wrong layer | derive bands from the Spatial Anchor's Y |
| 7 | **Direct-light vs scene arbitration differs between routes and from Philips** | `shim:331-336` vs `engine:136-146`; overlapping direct interfaces averaged (`shim:309-336`) | wrong winner when a game mixes `setCol` and events; truth not measured | measure with Philips engine via `ambx_replay`, then make both routes share one rule |
| 8 | **Lifecycle/result codes** | 3.2, 3.7, 3.12, 3.15, 9.4, section 4 | games that probe version/range/threading behave differently; `release()` frees events; `runThread` returns at once; `setAllEnabled` mutes scripts | align with SDK text (cheap, low risk) |
| 9 | **Unknown containers and undocumented script features** | `.amBX_ck` (12.3), level vocabulary (11.8), `amBX_G_Force` (11.5), loop token (8.7), HH/JPAK partial (12.5-12.6), IPCClient path (13.7), 87–98 % replay match | some titles/effects will play wrong or not at all | more captures per game; extend replay compare thresholds per title |
| 10 | **No timeline/intent on the wire; no writer** | section 17 | blocks the "reboot in 3D" goal: names, ranks, durations, fades are gone before the plugin sees them | share `player` with the plugin or add an intent side channel; add `.amBX_bn` writer using the editor trailer layout |

## 19. Verification toolkit (all exist today)

- SDK Virtual amBX Test Tool (patched copy, README step 5): drives every `IamBX*` call without a game.
- `ambx_play` over the 204 library files (`ambx-surface.md:199-203`): 204/204 pass; extend to compare against Philips output.
- `ambx_replay` + `ambx_compare.py` + `OPENRGB_AMBX_TRACE=<file>`: runs a captured `.ambx` through both the Philips engine and ours (87–98 % today).
- `smoke_ambx_parity.ps1`, `probe_ambx_shim.ps1`.
- `gw_sdk_tap.py` to inspect GW01 DeviceGrid/AmbxAux frames.
- amBX Diag and Direct Control on the Philips side for device placement ground truth.
- Real-runtime probing to settle the UNKNOWN rows (3.9, 5, 6.9, 6.10, 7.3, 11.19, 13.1): run the same calls against the stock Philips `ambxrt.dll` + engine, record via `amBX_service` output, compare. Docs/headers/export tables only; no disassembly.

## 20. Open questions this report could not settle

- Real arbitration rule for several direct `IamBX_Light` interfaces in one location.
- Whether `ANYHEIGHT` differs from `EVERYHEIGHT` in the engine.
- What the real runtime returns for out-of-range arguments (`OUT_OF_RANGE` or silent default).
- `.amBX_ck` format and the full `<level>` vocabulary.
- Whether any title depends on `amBX_getVersionInfo` or thread error codes.
- Philips "Enhanced Automatic" profile contents (not scripts; inside the FXGen plugins).

## 21. Appendix — effects-library vocabulary (204 files, `[L]`)

Tags: name 2056, state 1240, type 641, value 641, media 612, experience 612, importance 599, location 599, duration 599, object 599,
start_time 599, asset 444, retract 408, fragment 408, ambx 408, parameter 197, effect 197.
Asset types: `amBX_rgb_light` 475, `amBX_rumbler` 129, `amBX_fan` 37. Effects: `amBX_fade` 197.
Not in the library (appear only in game scripts): `<level>`, `<exclusive>`, `<height>`, `<when>`, `<repeat>`, `<at_end>`.
