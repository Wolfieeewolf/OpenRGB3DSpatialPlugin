# Game wrappers

Per-vendor SDK proxies that divert game lighting into OpenRGB over **SDK `:6742`** (pkt **12** push / **11** poll / **13** end-session). Inject shims push async so the game thread never waits on TCP. The plugin effect **Game → Game Wrappers → Game wrapper capture** remaps channels to OpenRGB destinations.

**Not for** mod-loader games (Stardew/SMAPI, Minecraft/Fabric) — those use **game integrations**, not these DLLs.

## Session lifecycle

Vendor DLL shims stay pre-installed (required before `LoadLibrary`). **Session clear:** Game wrapper capture’s in-plugin `GameWrapperSessionMonitor` clears Spatial when a catalogued exe exits (no always-on watcher required). Optional [`common/gw_session_watch`](common/gw_session_watch/) still spawns amBX soft helpers and can send pkt **13**. Catalog: [`common/gw_session_catalog.txt`](common/gw_session_catalog.txt). Watch install: [`common/install_gw_session_watch.ps1`](common/install_gw_session_watch.ps1).

## Layout

| Folder | Vendor / SDK | Status |
|--------|--------------|--------|
| [`common/`](common/) | Shared GW01 emit + SDK client + session watch + capture log + `gw_sdk_tap.py` | Live — used by every vendor shim |
| [`razer/`](razer/) | Razer Chroma (`RzChromaSDK*`) | **Live** |
| [`ambx/`](ambx/) | Philips amBX (`ambxrt.dll` / COM) | **Live** (Win32; LoadLibrary + Hell’s Highway COM) |
| [`logitech/`](logitech/) | Logitech LED Illumination / Lightsync | **Live** — x64 + Win32 shim, install/uninstall script (Terraria confirmed) |
| [`lightfx/`](lightfx/) | Dell Alienware LightFX (`LightFX.dll`) | **Live** — x64 + Win32 shim; **1×1** wash → Wash destination map (not amBX 9×3) |
| [`icue/`](icue/) | Corsair CgSDK / GameSdkEffects | **Live** — SemanticCue + **CgCueMap** animations → FeedMode::Icue Cue map (not amBX 9×3); Chernobylite JSON |
| [`gamesense/`](gamesense/) | SteelSeries GameSense via CS2 GSI | **Live** — in-plugin `Cs2GsiListener` → `gs:cs2` 1×1 + Event map; cfg install from UI (Python bridge = dev-only) |
| [`msi/`](msi/) | MSI Ambient Link | **Scaffold** — README + FIDELITY; shim after RE on a partner title |

Keep each vendor’s shim, install scripts, and catalogs **inside its own folder**. Do not share vendor-specific code across lanes — only `common/` (wire format + session watch) and the plugin capture effect are shared.

Local one-off elev/deploy scripts and RE dumps live under gitignored [`_later/`](_later/) and `ambx/_scratch/` — not part of the shipping tree.

**Multi-system titles.** If a game speaks Chroma and Ambient Link (or any two SDKs), install the shims you want and set **Lighting system** on Game wrapper capture (per-game preference). Auto keeps sticky handover; a named preference lets that vendor take the room immediately.

## Plugin (shared)

- Ingest: `GameLightingBridge::IngestFrame` (SDK pkt 12) / `ClearSnapshot` (pkt 13)
- Format: `engines/game/Game/GameLightingFormat.h` (keep `common/gw_udp_emit.*` in sync)
- SDK helpers: `common/gw_sdk_client.{h,cpp,py}` — connect `:6742`, find Spatial, push/poll/end
- Effect: **Game wrapper capture** — multi-destination remap + per-game profiles (holds the last frame until the game ends the session)

See [`Documentation/GAME_WRAPPERS.md`](../../Documentation/GAME_WRAPPERS.md).

## Razer (start here)

```powershell
cmake -S tools/game_wrappers/razer/chroma_shim -B tools/game_wrappers/razer/chroma_shim/build -A x64
cmake --build tools/game_wrappers/razer/chroma_shim/build --config Release
.\tools\game_wrappers\razer\install_chroma_shim.ps1 -GameExePath "D:\Steam\steamapps\common\DubWars\DubWars.exe"
```

Full Razer docs: [`razer/README.md`](razer/README.md).

## Logitech

```powershell
cmake -S tools/game_wrappers/logitech/led_shim -B tools/game_wrappers/logitech/led_shim/build -A x64
cmake --build tools/game_wrappers/logitech/led_shim/build --config Release
.\tools\game_wrappers\logitech\install_logitech_shim.ps1 -GameExePath "D:\path\to\game.exe"
```

Docs: [`logitech/README.md`](logitech/README.md).

## LightFX

```powershell
cmake -S tools/game_wrappers/lightfx/lightfx_shim -B tools/game_wrappers/lightfx/lightfx_shim/build32 -A Win32
cmake --build tools/game_wrappers/lightfx/lightfx_shim/build32 --config Release
.\tools\game_wrappers\lightfx\install_lightfx_shim.ps1 -GameExePath "D:\path\to\game.exe"
```

Docs: [`lightfx/README.md`](lightfx/README.md).

## amBX

```powershell
cmake -S tools/game_wrappers/ambx/ambx_shim -B tools/game_wrappers/ambx/ambx_shim/build32 -A Win32
cmake --build tools/game_wrappers/ambx/ambx_shim/build32 --config Release
.\tools\game_wrappers\ambx\install_ambx_shim.ps1 -GameExePath "D:\path\to\game.exe"
.\tools\game_wrappers\ambx\probe_ambx_shim.ps1   # optional smoke test
```

Docs: [`ambx/README.md`](ambx/README.md). Note: Hell’s Highway embeds amBX statically — use the COM / winmm bridge, not only a beside-exe shim.
