# Alienware LightFX / AlienFX game wrapper

Games keep calling Dell’s LightFX 2.0 API (`LightFX.dll`); our shim presents a virtual 27-zone cube and sends a **1×1 Keyboard wash** to the plugin over OpenRGB SDK `:6742` pkt 12 (destination map — **not** amBX 9×3). `LFX_Release` / process exit sends pkt **13**.

This folder is **LightFX-only**. GW01 `source` is `lfx:<GameExe.exe>`. Plugin **FeedMode::LightFx** uses the shared **Wash destination map** (same UI as iCUE Cue / GameSense Event — not amBX seat radar). Assign controllers / room bands, or **Template → Wash → whole room**.

Prior art: Aurora `Aurora-LightFXWrapper`, T-Troll alienfx-tools LightFX headers.

## Build shim (Windows)

Many AlienFX-era titles are **32-bit** — build Win32 first:

```powershell
cmake -S integrations/game_wrappers/lightfx/lightfx_shim -B integrations/game_wrappers/lightfx/lightfx_shim/build32 -A Win32
cmake --build integrations/game_wrappers/lightfx/lightfx_shim/build32 --config Release
```

x64 when needed:

```powershell
cmake -S integrations/game_wrappers/lightfx/lightfx_shim -B integrations/game_wrappers/lightfx/lightfx_shim/build -A x64
cmake --build integrations/game_wrappers/lightfx/lightfx_shim/build --config Release
```

Output: **`LightFX.dll`**.

## Install next to a game

Copy `LightFX.dll` (matching the game's bitness) beside the exe; keep any `LightFX.dll` the game ships so you can restore it. See [`../SUPPORTED_GAMES.md`](../SUPPORTED_GAMES.md).

## Zone model

LightFX location masks are a **3×3×3** room cube inside the shim. On `LFX_Update` we **max-blend** lit zones into one wash colour (front-only masks use the front plane). The plugin paints that colour onto Wash destinations — amBX seat radar is never used.

| API | Behaviour |
|-----|-----------|
| `LFX_Light` / `LFX_ActionColor*` | Stage colours into matching zone bits |
| `LFX_SetLightColor` | Stage one of 27 virtual lights |
| `LFX_Update` | Emit GW01 Keyboard **1×1** wash |
| Morph / pulse actions | Paint primary colour only (no timed animation yet) |

Path: shim → `gw_udp_emit` → async SDK pkt 12 → `GameLightingBridge` → Game wrapper capture (Wash destination map).

## Capture log

`%TEMP%\openrgb_gw_capture_<exe>_<pid>.log` — env `OPENRGB_GW_CAPTURE` same as Chroma.

## Games

Rough AlienFX/LightFX catalogue (~196 on PCGW). Verify `LightFX.dll` beside the exe before installing. Starter list: [`lightfx_games.txt`](lightfx_games.txt).

## References / compatibility notes

- Aurora-RGB/Aurora-Wrappers and Archomeda/lightfx-extender were used as prior art; both use cdecl (`STDCALL` empty unless `_STDCALL_SUPPORTED`).
- Some games only use LightFX after you enable AlienFX/LightFX in their options (lightfx-extender README).
- Community-reported LightFX games (archived AlienFX DB, unverified): Dying Light (x64), Guild Wars 2, XCOM: Enemy Unknown (Binaries\Win32), The Talos Principle (Bin and Bin\x64), PAYDAY 2, Metro: Last Light, Mass Effect 3, Hotline Miami, The Witcher 1/2, Shadow of Mordor, Serious Sam 3, This War of Mine, Hacknet. "Not compatible": Overwatch, Black Ops 1/2, The Crew, Broforce.
- The archive also lists Overlord II, but its binaries here contain no LightFX strings (only amBX), so treat that entry as unverified.
