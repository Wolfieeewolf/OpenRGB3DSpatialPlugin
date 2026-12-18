# Logitech LED Illumination / Lightsync game wrapper

Games keep calling Logitech’s LED Illumination SDK; our `LogitechLed.dll` (also installed as `LogitechLedEnginesWrapper.dll`) shim sends grids/colours to the plugin over OpenRGB SDK `:6742` pkt 12. `LogiLedShutdown` / process exit sends pkt **13**.

This folder is **Logitech-only**. Razer / amBX / LightFX / iCUE live in sibling folders.

**Not** G HUB’s ~845 auto-detected game profiles — those are binds/DPI/static Lightsync. Only **game-driven** titles that call the LED SDK belong here. Name dump: [`lightsync_games.txt`](lightsync_games.txt).

Prior art: Aurora `Aurora-LogiLEDWrapper`.

## Build shim (Windows)

```powershell
cmake -S tools/game_wrappers/logitech/led_shim -B tools/game_wrappers/logitech/led_shim/build -A x64
cmake --build tools/game_wrappers/logitech/led_shim/build --config Release
```

Output: **`LogitechLed.dll`**. Use `-A Win32` + `build32` for 32-bit games.

## Install next to a game

```powershell
.\tools\game_wrappers\logitech\install_logitech_shim.ps1 -GameExePath "D:\Steam\steamapps\common\SomeGame\game.exe"
```

Installs both `LogitechLed.dll` and `LogitechLedEnginesWrapper.dll` (same binary). Backs up originals once as `*.openrgb.bak`.

## Wire / plugin path

Same as Chroma: shim → `gw_udp_emit` → `gw_sdk_client` **async pkt 12** on OpenRGB `:6742` → `GameLightingBridge` → **Game wrapper capture** remap. Exit → pkt **13**.

GW01 `source` field is `logi:<GameExe.exe>` (24 bytes) so the banner, art lookup, and per-game profiles key off the title (not a generic “logitech” string).

## What maps where

| SDK call | GW01 channel |
|----------|----------------|
| `LogiLedSetLightingFromBitmap` (21×6 BGRA) | Keyboard DeviceGrid |
| `LogiLedSetLighting` / flash / pulse | Keyboard + Mouse + Mousepad + Headset + ChromaLink (solid) |
| `LogiLedSetLightingForTargetZone(Keyboard/Mouse/…)` | Matching device (Speaker → ChromaLink) |
| Per-key KeyName / scan / HID | Best-effort keyboard cell |

Flash/pulse do **not** animate yet — they paint a solid colour so the channel stays visible (same approach as Chroma hardware effects).

## Capture log

Same as Chroma: `%TEMP%\openrgb_gw_capture_<exe>_<pid>.log` via `OPENRGB_GW_CAPTURE`.

## Conflict note

Do not run stock G HUB LED SDK control for the same title while the shim is installed — the game talks to us, not G HUB. MSI Ambient Link / duplicate vendor stacks on the same Ubisoft titles are parked; use one wrapper lane per game.

## References (used to verify the shim)

- Official Logitech Gaming LED SDK v9.00 (docs, header, real `LogitechLedEnginesWrapper.dll` export list): the shim exports the same 31 functions (plus `LogiLedGetConfigOptionString`), cdecl, `bool` returns, 0-100 percentages.
- The real wrapper is a thin forwarder; it resolves the engine via `HKLM\SOFTWARE\Classes\CLSID\{A6519E67-7632-4375-AFDF-CAA889744403}\ServerBinary` (G HUB / LGS). Without that key a stock wrapper's `LogiLedInit` fails, so the shim also works on machines without G HUB.
- Bitmap layout (cell = byte offset / 4, 21x6 BGRA) follows the official doc table, cross-checked against Aurora-RGB/Aurora-Wrappers. Alpha 0 = leave key unchanged; `LogiLedExcludeKeysFromBitmap` keys are skipped.
- RGB.NET (DarthAffe) and tModLoader's Terraria patch confirm the calling convention and which calls Terraria makes.
- Flash/pulse interval semantics are not documented; the shim uses a full period of 2 x interval.

## Notes

- Games with anti-cheat may reject a replaced DLL; test with single-player titles.
- Both shims run with a static CRT, log in `sampled` mode by default (`OPENRGB_GW_CAPTURE=full` for everything) and skip identical frames.
- `install_logitech_shim.ps1 -Uninstall` restores the original DLLs.

