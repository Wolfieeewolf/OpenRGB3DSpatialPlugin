# Game wrappers (universal Chroma middleman)

Titles keep calling their vendor lighting SDK; our per-vendor shim sends full grids into OpenRGB. **Razer** and **amBX** are live; **Logitech** LED Illumination (Terraria confirmed) and **LightFX** (Race The Sun confirmed) shims are live under `tools/game_wrappers/{logitech,lightfx}/`. Corsair iCUE (CgSDK) and MSI Ambient Link are parked until those land — one wrapper per game so stacks do not fight.

**amBX:** wrappers are a **thin interpreter** (game still speaks amBX → GW01). The plugin **Game wrapper capture → amBX wrapper** section checks the bridge and maps the cube; users must **not** need Philips USB or the Full Installer. Lights: **3×3×3** → **9×3** Keyboard DeviceGrid; fan/rumble: **AmbxAux** (`frame_type=3`). Install once: elevated `tools/game_wrappers/ambx/install_ambx_bridge.ps1 -Mode local`. Details: [`tools/game_wrappers/ambx/README.md`](../tools/game_wrappers/ambx/README.md).

Vendor code is isolated under `tools/game_wrappers/<vendor>/` so changing one SDK cannot break another. Only the shared wire (`common/`) and the plugin capture effect are cross-vendor.

**Scope (live):** titles that load a local Razer Chroma SDK DLL (`RzChromaSDK64.dll` / `RzChromaSDK.dll`). Drop in the Razer shim → Spatial over OpenRGB SDK **:6742**.

Games without that hook (Stardew, Minecraft, …) stay on **game integrations** (SMAPI / Fabric mods → telemetry SDK packets or a dedicated emitter), not the DLL mapper.

## Architecture (one-port doctrine)

Primary inbound door is OpenRGB’s SDK server (`:6742`) — same model as Minecraft Fabric and Movie Sync. Spatial remaps semantic grids onto real `RGBController` hardware (including USB Philips amBX / MadCatz Cyborg). Those USB controllers stay **hardware-only** sinks; they do not speak GW01.

```
Game / tools  →  vendor shim or ambx_play / soft
              →  OpenRGB SDK TCP :6742  (plugin pkt 12 push, async from inject)
              →  GameLightingBridge::IngestFrame
              →  Game wrapper capture effect → OpenRGB devices

UnInit / exit / gw_session_watch
              →  OpenRGB SDK TCP :6742  (plugin pkt 13 EndSession)
              →  GameLightingBridge::ClearSnapshot

Capture tools →  OpenRGB SDK TCP :6742  (plugin pkt 11 poll)
              →  GameWrapperSdk mirrors the same GW01 snapshot
```

- **Shim is per-vendor, not per-game** — one Razer DLL (`RzChromaSDK64.dll` / `RzChromaSDK.dll`) installed next to each Chroma title (must exist before the game `LoadLibrary`s it).
- **Session supervisor** — `gw_session_watch` (catalog in `tools/game_wrappers/common/gw_session_catalog.txt`; vendors `chroma`, `ambx`, `logitech`, `lightfx`) starts only the active vendor’s helpers and clears Spatial on game exit so amBX/Chroma leftovers cannot mix. DLL shims are not swapped on the fly.
- **Plugin owns remapping** — game says “keyboard”; you can send that channel to several OpenRGB targets at once (e.g. headset **and** ceiling). The last frame is held until the game ends the session (pkt `13`) — Chroma titles can idle for minutes.
- **One owner at a time** — the source that is currently sending keeps the room; a different vendor/game only takes over after ~1.5 s of silence (amBX variants count as one owner, `logi:` and `lfx:` of the same exe do not). End-of-session only clears the room for the source that owns it. Frames that lose arbitration are dropped silently.
- **Custom / virtual controllers work** — a keyboard inside a custom controller is matched per LED by its real device, and UV spans that device only, not the whole custom controller. Peripheral destinations match any controller of that device type; with Max-blend off the first mapped device (Keyboard, Mouse, Mousepad, Headset, Keypad, ChromaLink) wins a given LED.
- **Overlay vs LEDs** — the GPU room overlay has no per-LED controller, so it shows the room wash only; per-key detail appears on the LEDs and in the controller view.
- **Source name** is 24 bytes on the wire (`logi:` / `lfx:` + exe), so long exe names are truncated; saved profiles key on the truncated string.
- **Logitech / LightFX shims** log in `sampled` mode by default (`OPENRGB_GW_CAPTURE=full` to record everything), skip identical frames (250 ms keep-alive) and never do network/file work in `DllMain`.
- **Emit path:** `gw_udp_emit` builds GW01 and `gw_sdk_client` pushes pkt `12` on a worker thread (inject must not block on TCP). `PushEndSession` / pkt `13` clears the bridge. SDK server off → no lights. Do not point shims at `UpdateLEDs`; that bypasses spatial remap and cannot carry AmbxAux fan/rumble.
- Live tap: `python tools/game_wrappers/common/gw_sdk_tap.py` (OpenRGB SDK server + this plugin loaded). File logs remain: `%TEMP%\openrgb_gw_capture_*.log`. Session watch log: `%TEMP%\openrgb_gw_session_watch.log`.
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

Device slots (fixed, universal): Keyboard, Mouse, Mousepad, Headset, Keypad, ChromaLink.

Grids are sent **verbatim**. The capture effect samples real cells on the **matched OpenRGB controller** (local UV), or room XYZ bands for spatial targets — not a single room-wide average unless you map to Whole room.

## Capture effect — multi-destination remap + per-game profiles

Each of the six Chroma slots has:

1. **Enable** — use this game channel at all.
2. **→ play on** — **multi-check** menu of OpenRGB destinations (peripheral types and/or room regions). One stream can light several targets; overlapping LEDs use **max-blend** (keep the brighter colour) when that option is on.

| Target | What lights |
|--------|-------------|
| Keyboard / Mouse / Mousepad / Headset / Keypad | Matching OpenRGB device types only |
| Room lights (all strips) | Any OpenRGB controller in the map |
| Whole room / Desk / Floor / Ceiling / Left / Right | LEDs in that room XYZ band |

**amBX lane:** **amBX wrapper** setup (bridge status, copy install command, map cube) plus Live feed compass when the source is amBX or the Keyboard slot is a **9×3** cube. Destination map keeps the Keyboard / “amBX cube” row; spatial sampling still uses Top/Mid/Bot × compass.

**Banner:** the top of the panel shows the running game: its art, which system it talks (amBX / Chroma / Lightsync / LightFX) and whether the feed is live. GW01 `source` (24 bytes): `amBX:<exe>`, bare exe (Chroma), `logi:<exe>`, `lfx:<exe>`. The plugin finds the running exe and looks for art **on this PC only**, in this order:

| Source | Name from | Art from |
|--------|-----------|----------|
| Steam | `steamapps/appmanifest_*.acf` (installdir → appid, name) | `<Steam>/appcache/librarycache/<appid>/library_hero` or `header`, else `library_600x900` |
| Game Pass | `MicrosoftGame.Config` next to the game | its `SplashScreenImage`, else the square logos |
| GOG | `goggame-<id>.info` (untested here) | `goggame-<id>.ico` |
| Epic | `ProgramData/Epic/EpicGamesLauncher/Data/Manifests/*.item` (untested here) | none |
| Anything else | exe ProductName (unless it is an engine/OS name), else the game folder | exe icon |

Nothing is downloaded and no art is copied; the banner draws the launcher's own files. An online fallback (SteamGridDB, libretro-thumbnails) would be opt-in, since it sends the game name out.

**amBX devices:** every placed light takes the room radar colour of where it sits (Auto). Each row can **pin** the light to one zone (N … NW, Centre — like moving an amBX light to a spot), be **left out** of amBX games, or be **dimmed**. Pins are keyed by controller name @ location (plus zone/LED item for split controllers) and saved in the effect settings as `ambx_pins`; only changed rows are stored.

**Game profile** (effect UI):

- Auto-switches with the live shim source (`DubWars.exe`, `Cat_Quest_II.exe`, `amBX`, …).
- **Save** (button, context menu, **Ctrl+S**), **Copy** from another saved game, **Reset**, **Template** (Keyboard→whole room / all→whole room / peripheral identity / **amBX cube → whole room**).
- Idle channels dim when the live snapshot is not painting them.
- Default for a new game: Keyboard→whole room when a keyboard matrix is live; otherwise enable active channels. ChromaLink stays off by default so washes do not bury keyboard fire.

Maps are stored **per game** inside the effect settings JSON. Saving the effect (or Ctrl+S on the profile panel) keeps every game’s map so the next session restores it automatically.

## Capture logs

While a shimmed game runs, the DLL writes `%TEMP%\openrgb_gw_capture_<exe>_<pid>.log` (pointer: `openrgb_gw_capture_latest.log`). `UnInit` and process detach both flush the session summary. Env `OPENRGB_GW_CAPTURE`: `full` (default) / `sampled` / `0`.

**SDK tap:** with OpenRGB’s SDK server enabled and this plugin loaded, run:

`python tools/game_wrappers/common/gw_sdk_tap.py`

Polls plugin packet `11` (`kSdkGwGetFrame`) and prints DeviceGrid / AmbxAux summaries. Shared client: `common/gw_sdk_client.py` / `gw_sdk_client.cpp` (also used for push pkt `12`).

## Build / install

- Index: [`tools/game_wrappers/README.md`](../tools/game_wrappers/README.md)
- Razer: [`tools/game_wrappers/razer/README.md`](../tools/game_wrappers/razer/README.md)
- Logitech: [`tools/game_wrappers/logitech/README.md`](../tools/game_wrappers/logitech/README.md)
- LightFX: [`tools/game_wrappers/lightfx/README.md`](../tools/game_wrappers/lightfx/README.md)
- amBX: [`tools/game_wrappers/ambx/README.md`](../tools/game_wrappers/ambx/README.md) — `install_ambx_bridge.ps1` + `smoke_ambx_parity.ps1`
