# Game wrappers (universal Chroma middleman)

Titles keep calling their vendor lighting SDK; our per-vendor shim sends full grids into OpenRGB. **Razer**, **amBX**, **Logitech** (Terraria), **LightFX** (Race The Sun), and **Corsair iCUE / CgSDK** (Chernobylite) are live. **GameSense** for CS2 is Valve **GSI** listened **inside the plugin** (`Cs2GsiListener` → `gs:cs2` via `IngestFrame`, same path as SDK pkt 12). **LightFX / iCUE / GameSense / MSI (planned)** share one **Wash/Cue/Event destination-map** UI (`SemanticWashCopyFor` — not amBX seat radar). amBX stays the cube/radar odd one out. **iCUE** emits GW01 **SemanticCue (type 4)** (winner name / kind / priority / active set + wash RGB hint); the bridge synthesizes Keyboard 1×1 for the Cue map. Per-game **`CgCueMap`** JSON (shipped under `integrations/game_wrappers/icue/cg_cue_maps/`, also `:/game_wrappers/cg_cue_maps/`) owns palette / animation / zone looks — Chernobylite first; unknown cues fall back to wash RGB or a hash palette. **MSI Ambient Link** is scaffolded under `integrations/game_wrappers/msi/` (shim awaits game RE). When a title can feed **two or more** systems, set **Lighting system** (per-game `preferred_system`) so the chosen GW01 vendor wins immediately.

**Later (not started):** a separate **profile wrapper** effect that reuses this GW01 / destination-map stack to play **downloaded vendor lighting profiles** (Razer / iCUE / MSI / Logitech / …) on Spatial hardware — after the live game-wrapper lane is finished.

**amBX:** wrappers are a **thin interpreter** (game still speaks amBX → GW01). The plugin **Game wrapper capture → amBX wrapper** section checks the bridge; place/pin lights under **amBX devices**. Users must **not** need Philips USB or the Full Installer. Lights: **3×3×3** → **9×3** Keyboard DeviceGrid; fan/rumble: **AmbxAux** (`frame_type=3`). Install once: elevated `integrations/game_wrappers/ambx/install_ambx_bridge.ps1 -Mode local`. Details: [`integrations/game_wrappers/ambx/README.md`](../integrations/game_wrappers/ambx/README.md).

Vendor code is isolated under `integrations/game_wrappers/<vendor>/` so changing one SDK cannot break another. Only the shared wire (`common/`) and the plugin capture effect are cross-vendor.

**Scope (live):** titles that load a local Razer Chroma SDK DLL (`RzChromaSDK64.dll` / `RzChromaSDK.dll`). Drop in the Razer shim → Spatial over OpenRGB SDK **:6742**.

Games without that hook (Stardew, Minecraft, …) stay on **game integrations** (SMAPI / Fabric mods → telemetry SDK packets or a dedicated emitter), not the DLL mapper.

## Architecture (one-port doctrine)

Primary inbound door is OpenRGB’s SDK server (`:6742`) — same model as Minecraft Fabric and Movie Sync. Spatial remaps semantic grids onto real `RGBController` hardware (including USB Philips amBX / MadCatz Cyborg). Those USB controllers stay **hardware-only** sinks; they do not speak GW01.

**Prefer OpenRGB SDK / plugin APIs first; reuse before inventing.** Shims and in-plugin adapters should push or ingest through existing ORGB paths (SDK `:6742` pkt 11/12/13, `GameLightingBridge::IngestFrame`, plugin-specific packets). Across wrappers, share `common/` (emit, SDK client, source tags), one capture effect, and shared UI helpers (`SemanticWashCopyFor`, destination maps) — do not fork a second server, wire format, or remapper per vendor. Only invent a new protocol or side channel when OpenRGB (or an existing plugin helper) cannot express the need (e.g. Valve GSI is HTTP-only — listen in-plugin, then pack GW01 and ingest). Do not bypass Spatial with direct `UpdateLEDs`.

```
Game / tools  →  vendor shim or ambx_play / soft
              →  OpenRGB SDK TCP :6742  (plugin pkt 12 push, async from inject)
              →  GameLightingBridge::IngestFrame
              →  Game wrapper capture effect → OpenRGB devices

UnInit / exit / in-plugin session monitor (or optional gw_session_watch)
              →  GameLightingBridge::ClearSnapshot  (pkt 13 if from external watch)

Capture tools →  OpenRGB SDK TCP :6742  (plugin pkt 11 poll)
              →  GameWrapperSdk mirrors the same GW01 snapshot
```

- **Shim is per-vendor, not per-game** — one Razer DLL (`RzChromaSDK64.dll` / `RzChromaSDK.dll`) installed next to each Chroma title (must exist before the game `LoadLibrary`s it).
- **Session end (preferred)** — while **Game wrapper capture** is loaded, `GameWrapperSessionMonitor` polls the same catalog (`gw_session_catalog.txt`, also embedded in the plugin) and calls `ClearSnapshot` when the active catalogued exe exits. No always-on `gw_session_watch` needed for room clear. Optional: `gw_session_watch` still spawns amBX soft helpers and can send pkt `13` if you want that outside OpenRGB. Vendors in catalog: `chroma`, `ambx`, `logitech`, `lightfx`, `icue`.
- **Session lifecycle** — **Idle** (Hub, empty bridge) → **in-game** (wrapper emits, vendor panel, lights) → **close** (shim Detach / in-plugin monitor / optional watch → `ClearSnapshot`) → **Idle** again. Mid-game Chroma pauses keep the last frame and the vendor panel until the session ends; they do not leave a sticky “last mode” after exit.
- **Plugin owns remapping** — game says “keyboard”; you can send that channel to several OpenRGB targets at once (e.g. headset **and** ceiling). The last frame is held until the game ends the session (pkt `13`) — Chroma titles can pause for minutes without ending the session.
- **One owner at a time** — the source that is currently sending keeps the room; a different vendor/game only takes over after ~200 ms of silence (amBX variants count as one owner, `logi:` and `lfx:` of the same exe do not). End-of-session only clears the room for the source that owns it. Frames that lose arbitration are dropped silently.
- **Custom / virtual controllers work** — a keyboard inside a custom controller is sampled per LED by its real device (UV spans that device only). Logitech/Razer channels assign **placed controllers** by key (`name@location`); identity templates still seed from OpenRGB `device_type`. With Max-blend off, the first assigned channel that hits an LED wins.
- **Overlay vs LEDs** — the GPU room overlay has no per-LED controller, so it shows the room wash only; per-key detail appears on the LEDs and in the controller view.
- **Source name** is 24 bytes on the wire (`logi:` / `lfx:` + exe), so long exe names are truncated; saved profiles key on the truncated string.
- **Logitech / LightFX shims** log in `sampled` mode by default (`OPENRGB_GW_CAPTURE=full` to record everything), skip identical frames (250 ms keep-alive) and never do network/file work in `DllMain`.
- **Emit path:** `gw_udp_emit` builds GW01 and `gw_sdk_client` pushes pkt `12` on a worker thread (inject must not block on TCP). `PushEndSession` / pkt `13` clears the bridge. SDK server off → no lights. Do not point shims at `UpdateLEDs`; that bypasses spatial remap and cannot carry AmbxAux fan/rumble.
- Live tap: `python integrations/game_wrappers/common/gw_sdk_tap.py` (OpenRGB SDK server + this plugin loaded). File logs remain: `%TEMP%\openrgb_gw_capture_*.log`. Session watch log: `%TEMP%\openrgb_gw_session_watch.log`.
- Install script ensures registry `HKLM\SOFTWARE\WOW6432Node\Razer Chroma SDK` `Enable=1` (needed by Colore; harmless otherwise).

## Finding more DLL games

Look in a game folder for any of:

| Marker | Meaning |
|--------|---------|
| `Corale.Colore.dll` (often `*_Data\Managed\`) | Unity + Colore → needs `RzChromaSDK64.dll` (or x86 `RzChromaSDK.dll`) beside the exe |
| `CChromaEditorLibrary.dll` / `UnityNativeChromaSDK*` | Native/editor bridge → loads `RzChromaSDK*.dll` |
| Shipping `RzChromaSDK*.dll` | Already expects a local SDK DLL — replace with our shim (keep a `.bak`) |

Skip titles that only light via Synapse cloud / no local SDK load, and skip mod-loader games (use integrations instead).

## Wire format (GW01)

| `frame_type` | Size | Meaning |
|--------------|------|---------|
| `2` DeviceGrid | 45 B + `rows*cols*3` | Full Chroma / amBX cube matrix (RGB888, row-major) for one device |
| `3` AmbxAux | 45 B + 27 B | amBX fan/rumble sideband: 1×9 RGB = (fan, rumble intensity, rumble speed)×255 |
| `4` SemanticCue | 129 B + `active_count×44` | Named iCUE CgSDK winner + active set (+ optional wash RGB); plugin synthesizes Keyboard 1×1 |

Device slots (fixed GW01 / Chroma-style): Keyboard, Mouse, Mousepad, Headset, Keypad, ChromaLink.
OpenRGB destination for the Mousepad slot is `DEVICE_TYPE_MOUSEMAT` (“Mousemat” in OpenRGB UI).

Grids are sent **verbatim**. The capture effect samples real cells on the **matched OpenRGB controller** (local UV), or room XYZ bands for spatial targets — not a single room-wide average unless you map to Whole room.

## Capture effect — vendor modes + per-game profiles

Still **one effect** (“Game wrapper capture”). UI shells live under **`ui/forms/GameWrapper*.ui`** (StatusCard widget in `ui/widgets/`); the effect only wires signals and fills dynamic pin/channel rows. The live GW01 source picks which panel and which lighting pipeline run — like switching effects: you would not put Screen Mirror sliders on Spiral, and you do not run amBX pins/radar while Logitech or Razer owns the feed.

The panel is a banner plus four tabs, all **PluginCards**: **Live** (what the game sends now), **Lights** (amBX light rows, or the Game profile map for other systems), **Feel** (wind and rumble, left/right, and the amBX kit outputs) and **Setup** (your games: amBX and CS2 status, the two-systems picker, signal details). The banner says when the SDK server is off. Render path: **amBX only** → 9×3 compass + pins; **wash modes** → flat Keyboard colour via **destination map** (controllers / room bands); Logitech/Razer → channel cards. No non-amBX feed uses the seat radar.

| Live source | Mode | What you see | What lights the room |
|-------------|------|--------------|----------------------|
| (none) | Hub / idle | Setup tab; Live says to start a game | off (bridge empty) |
| `amBX…` | amBX | **Live** Top/Mid/Bottom radars + wind/rumble; **Lights** rows; **Feel** left/right | Radar by seat + optional pins |
| `logi:` | Logitech | **Live** channel cards; **Lights** Game profile | Assigned controllers / room bands |
| bare exe | Razer | Same channel + profile cards | Assigned controllers / room bands |
| `lfx:` | LightFX | **Live** wash swatch; **Lights** map | Assigned controllers / room bands |
| `gs:` | GameSense (CS2 GSI) | **Live** event swatch; **Lights** map | Assigned controllers / room bands |
| `cg:` | iCUE CgSDK | **Live** cue swatch; **Lights** map | Assigned controllers / room bands |
| after exit | Hub / idle | pkt `13` clears bridge + banner → idle page | off |

**Template** (Logitech / Razer / **wash modes**, under Game profile): identity (Logi/Razer), Keyboard/Wash/Cue/Event→whole room, all→whole room (Logi/Razer). amBX has no destination templates — radar only. Profiles still save **per game**.

**Wash model (LightFX / iCUE / GameSense):** each lane paints a **1×1** Keyboard wash colour; you choose which OpenRGB controllers / room bands get it (default destination map). Chernobylite has 16 `SDKL_*` cues driven by **`CgCueMap`** (breathe / flash / edges / bar / … on the Cue map); CS2 GSI (in-plugin) maps flash/health/bomb; LightFX max-blends its 27 zones into that wash. **Not** the amBX 9×3 compass. Override maps: `%LOCALAPPDATA%\OpenRGB\cg_cue_maps\<game>.json`.

### Channels (Logitech / Razer; wash modes show Wash/Cue/Event only)

Each of the six game channels is **one PluginCard**:

1. **On** (header) — use this game channel at all; Idle/Live status chip.
2. **Live look** — swatch + mini-grid + short status in the body.
3. **→ controllers** — **multi-check** menu of **placed scene controllers** (same list as the 3D grid) plus optional **room bands**. One channel can drive several controllers; unassigned channels stay silent even while the game still sends that slot. Overlapping LEDs use **max-blend** when that option is on.

| Destination | What lights |
|-------------|-------------|
| Controllers (checklist) | Exact placed transforms (`name@location`, zone placements included) |
| Whole room / Desk / Floor / Ceiling / Left / Right | LEDs in that room XYZ band (optional extras) |

Default / identity template: **Keyboard / Mouse / Headset** only — each binds placed controllers whose OpenRGB `device_type` matches (keyboard/laptop, mouse, headset/stand). Mousepad and Keypad stay off until a game sends them (then they bind by type). **Chroma Link stays off** with no destinations until you enable it and assign controllers.

**Chroma Link** (Razer): five virtual LEDs (CL1–CL5) for 3rd-party Chroma ecosystem devices (strips, cases, lights) — not a whole-room wash and not “every non-keyboard.” CL1 is the base colour on all linked LEDs; CL2–CL5 are optional motion overlays. Assign OpenRGB LED-strip / case / light / accessory placements under → controllers. Destination maps store **controller keys** and/or spatial bands only (no type-bit destinations).

**amBX:** no channel→controller map — Top/Mid/Bottom radars + pins. **LightFX / iCUE / GameSense:** shared Wash/Cue/Event destination map (controllers + room bands); never the amBX compass.

**Link card** (under the banner): Minecraft-style status — SDK / Feed / vendor dots, a **Quality** bar (clean packets), and a **Rate** bar (updates/s). The **SDK** dot probes `localhost:6742` (throttled); tooltip says “server running” or “not running” on that port. Plain titles like “Hell’s Highway — live” instead of the old pipe line.

**Banner:** the top of the panel shows the running game: its art, which system it talks (amBX / Chroma / Lightsync / LightFX / iCUE / GameSense) and whether the feed is live. GW01 `source` (24 bytes): `amBX:<exe>`, bare exe (Chroma), `logi:<exe>`, `lfx:<exe>`, `cg:<exe>`, `gs:cs2`. The plugin finds the running exe and looks for art **on this PC only**, in this order:

| Source | Name from | Art from |
|--------|-----------|----------|
| Steam | `steamapps/appmanifest_*.acf` (installdir → appid, name) | `<Steam>/appcache/librarycache/<appid>/library_hero` or `header`, else `library_600x900` |
| Game Pass | `MicrosoftGame.Config` next to the game | its `SplashScreenImage`, else the square logos |
| GOG | `goggame-<id>.info` (untested here) | `goggame-<id>.ico` |
| Epic | `ProgramData/Epic/EpicGamesLauncher/Data/Manifests/*.item` (untested here) | none |
| Anything else | exe ProductName (unless it is an engine/OS name), else the game folder | exe icon |

Nothing is downloaded and no art is copied; the banner draws the launcher's own files. An online fallback (SteamGridDB, libretro-thumbnails) would be opt-in, since it sends the game name out.

**amBX devices** (amBX mode only): every placed light takes the room radar colour of where it sits (Auto). Each row can **pin** the light to one zone (N … NW, Centre — like moving an amBX light to a spot), be **left out** of amBX games, or be **dimmed**. Pins are keyed by controller name @ location (plus zone/LED item for split controllers) and saved in the effect settings as `ambx_pins`; only changed rows are stored. They do **not** apply to Logitech, Razer, or LightFX sessions.

**Game profile** (effect UI):

- Auto-switches with the live shim source (`logi:Terraria.exe`, `DubWars.exe`, `amBX…`, `lfx:…`).
- **Save** (button, context menu, **Ctrl+S**), **Copy** from another saved game, **Reset**, **Template** (Logitech/Razer/Hub: identity by type / Keyboard→whole room / all→whole room).
- Idle channels dim when the live snapshot is not painting them.
- Default for a new game: Keyboard / Mouse / Headset identity; Mousepad/Keypad only if the game sends them; Chroma Link never auto-enabled.

Maps are stored **per game** inside the effect settings JSON. Saving the effect (or Ctrl+S on the profile panel) keeps every game’s map so the next session restores it automatically.

## Capture logs

While a shimmed game runs, the DLL writes `%TEMP%\openrgb_gw_capture_<exe>_<pid>.log` (pointer: `openrgb_gw_capture_latest.log`). `UnInit` and process detach both flush the session summary. Env `OPENRGB_GW_CAPTURE`: `full` (default) / `sampled` / `0`.

**SDK tap:** with OpenRGB’s SDK server enabled and this plugin loaded, run:

`python integrations/game_wrappers/common/gw_sdk_tap.py`

Polls plugin packet `11` (`kSdkGwGetFrame`) and prints DeviceGrid / AmbxAux summaries. Shared client: `common/gw_sdk_client.py` / `gw_sdk_client.cpp` (also used for push pkt `12`).

## Build / install

- Index: [`integrations/game_wrappers/README.md`](../integrations/game_wrappers/README.md)
- Razer: [`integrations/game_wrappers/razer/README.md`](../integrations/game_wrappers/razer/README.md)
- Logitech: [`integrations/game_wrappers/logitech/README.md`](../integrations/game_wrappers/logitech/README.md)
- LightFX: [`integrations/game_wrappers/lightfx/README.md`](../integrations/game_wrappers/lightfx/README.md)
- amBX: [`integrations/game_wrappers/ambx/README.md`](../integrations/game_wrappers/ambx/README.md) — `install_ambx_bridge.ps1` + `smoke_ambx_parity.ps1`
