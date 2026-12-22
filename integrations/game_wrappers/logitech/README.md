# Logitech LED Illumination / Lightsync game wrapper

Games keep calling Logitech’s LED Illumination SDK; our `LogitechLed.dll` (also installed as `LogitechLedEnginesWrapper.dll`) shim sends grids/colours to the plugin over OpenRGB SDK `:6742` pkt 12. `LogiLedShutdown` / process exit sends pkt **13**.

This folder is **Logitech-only**. Razer / amBX / LightFX / iCUE live in sibling folders.

**Not** G HUB’s ~845 auto-detected game profiles — those are binds/DPI/static Lightsync. Only **game-driven** titles that call the LED SDK belong here. Name dump: [`lightsync_games.txt`](lightsync_games.txt).

Prior art: Aurora `Aurora-LogiLEDWrapper`.

## Build shim (Windows)

```powershell
cmake -S integrations/game_wrappers/logitech/led_shim -B integrations/game_wrappers/logitech/led_shim/build -A x64
cmake --build integrations/game_wrappers/logitech/led_shim/build --config Release
```

Output: **`LogitechLed.dll`**. Use `-A Win32` + `build32` for 32-bit games.

## Install next to a game

Copy `LogitechLed.dll` (matching the game's bitness) beside the exe, and again as `LogitechLedEnginesWrapper.dll` (same binary). Keep the game's originals to restore. See [`../SUPPORTED_GAMES.md`](../SUPPORTED_GAMES.md).

## Wire / plugin path

Same as Chroma: shim → `gw_udp_emit` → `gw_sdk_client` **async pkt 12** on OpenRGB `:6742` → `GameLightingBridge` → **Game wrapper capture** remap. Exit → pkt **13**.

GW01 `source` field is `logi:<GameExe.exe>` (24 bytes) so the banner, art lookup, and per-game profiles key off the title (not a generic “logitech” string).

## What maps where

| SDK call | GW01 channel |
|----------|----------------|
| `LogiLedSetLightingFromBitmap` (21×6 BGRA) | Keyboard DeviceGrid |
| `LogiLedSetLighting` / flash / pulse | Keyboard + Mouse + Mousepad + Headset + Speakers (solid) |
| `LogiLedSetLightingForTargetZone(Keyboard/Mouse/Mousemat/Headset/Speaker)` | Matching device; each zone kept (1×N row, up to 8 zones) |
| G-keys, logo, badge | Keypad slot (shown as "G-keys and logo") |
| Per-key KeyName / scan / HID | Best-effort keyboard cell |

Flash/pulse do **not** animate yet — they paint a solid colour so the channel stays visible (same approach as Chroma hardware effects).

## Log

The DLL users get writes no log and has no debug switches in it. For work on the wrapper, build the
dev copy (`build_shims.ps1 -Dev`, into `out-dev/`): it logs, see [`../common/README.md`](../common/README.md).
Never give a dev copy to users.

## Conflict note

Do not run stock G HUB LED SDK control for the same title while the shim is installed — the game talks to us, not G HUB. If a game can use two systems, install one wrapper, or pick the system on the Setup tab.

## References (used to verify the shim)

- Official Logitech Gaming LED SDK v9.00 (docs, header, real `LogitechLedEnginesWrapper.dll` export list): the shim exports the same 31 functions (plus `LogiLedGetConfigOptionString`), cdecl, `bool` returns, 0-100 percentages.
- The real wrapper is a thin forwarder; it resolves the engine via `HKLM\SOFTWARE\Classes\CLSID\{A6519E67-7632-4375-AFDF-CAA889744403}\ServerBinary` (G HUB / LGS). Without that key a stock wrapper's `LogiLedInit` fails, so the shim also works on machines without G HUB.
- Bitmap layout (cell = byte offset / 4, 21x6 BGRA) follows the official doc table, cross-checked against Aurora-RGB/Aurora-Wrappers. Alpha 0 = leave key unchanged; `LogiLedExcludeKeysFromBitmap` keys are skipped.
- RGB.NET (DarthAffe) and tModLoader's Terraria patch confirm the calling convention and which calls Terraria makes.
- Flash/pulse interval semantics are not documented; the shim uses a full period of 2 x interval.

## Notes

- Games with anti-cheat may reject a replaced DLL; test with single-player titles.
- Both shims run with a static CRT and skip identical frames.
- To go back to stock, put the game's original DLLs back.

