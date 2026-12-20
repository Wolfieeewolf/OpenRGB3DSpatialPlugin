# Logitech LED shim: fidelity checklist and gap report

Goal: `LogitechLed.dll` / `LogitechLedEnginesWrapper.dll` shim behaves 1:1 like the real
Logitech Gaming LED SDK from a game's point of view, then forwards frames to OpenRGB (GW01).

Sources (all public; no vendor binaries are stored in this repo):

- Official **Logitech Gaming LED SDK v9.00** (docs PDF, `LogitechLEDLib.h`, real wrapper DLL export/string tables).
- Aurora-RGB/Aurora-Wrappers `Aurora-LogiLEDWrapper` (bitmap `BITLOC_*` table, reverse-engineered).
- DarthAffe/RGB.NET Logitech provider (calling convention, call order, zone use).
- tModLoader `NativeMethods.cs.patch` (how vanilla Terraria calls the SDK).

Status key: MATCH / PARTIAL / MISSING / DIFFERENT / UNKNOWN.

## 1. Binary surface

| Item | Official behaviour | Our shim | Status | Verify |
|---|---|---|---|---|
| Export list | Real wrapper exports 31 `LogiLed*` functions (x86 and x64 identical) | Same 31 + `LogiLedGetConfigOptionString` (header declares it; real DLL does not export it) | MATCH | `dumpbin /exports` diff (done 2026-12-16) |
| Calling convention | cdecl, `bool` return (RGB.NET, Terraria P/Invoke) | cdecl via `.def`, `bool` | MATCH | Terraria / any game |
| DLL names | Games ship `LogitechLedEnginesWrapper.dll` (x86/x64 variants); legacy builds link `LogitechLEDLib.lib` which loads `LogitechLed.dll` from LGS | Installer copies shim under both names, backs up originals | MATCH | install script + game launch |
| Engine discovery | Wrapper reads `HKLM\SOFTWARE\Classes\CLSID\{A6519E67-7632-4375-AFDF-CAA889744403}\ServerBinary` and loads the G HUB / LGS engine; imports only KERNEL32, ADVAPI32, VERSION, MSVCR120 | Shim never loads an engine; always "connected" | DIFFERENT (intended) | Stock wrapper's `LogiLedInit` returns false without G HUB; shim returns true |
| Multiple clients | SDK allows one controlling client; newest `Init` takes over | Each process emits its own `logi:<exe>` source; plugin picks per its profiles | DIFFERENT (intended) | Two games at once |
| Bitness | x86 and x64 wrappers | Build x64 (`build`) and Win32 (`build32`) separately | MATCH: both built (static CRT) and installer refuses a mismatched architecture; Win32 confirmed with Terraria | Other 32-bit titles |

## 2. Lifecycle

| Function | Official | Ours | Status |
|---|---|---|---|
| `LogiLedInit` | Saves current lighting of all devices, stops running effects, false if LGS not reachable | Clears effects and exclusions, blanks state, begins capture session, returns true | PARTIAL (no "save current device lighting" because we do not own hardware) |
| `LogiLedInitWithName` | Name shown in LGS applet view, set only on first Init | Logs name; source key stays `logi:<exe>` | PARTIAL (name not used for banner/profile) |
| `LogiLedGetSdkVersion` | Real installed SDK version | Fake 9.87.0 | UNKNOWN (value games compare against) |
| `LogiLedShutdown` | Restores last saved lighting, frees memory | Stops effects, sends `EndSession` to plugin | DIFFERENT (intended: plugin releases the game's lighting) |
| Pre-init calls | All functions return false before Init | Most return `false`/`g_init`; config-option calls return true | MATCH |
| "Do not call SetLighting immediately after Init" | Real engine may drop early calls | Shim never drops | MATCH (more permissive) |

## 3. Target device and whole-device lighting

| Function | Official | Ours | Status |
|---|---|---|---|
| `LogiLedSetTargetDevice` | Bitmask MONO=1, RGB=2, PERKEY=4, ALL=7. Subsequent calls only affect those device families | Stores mask; whole-device and bitmap writes are gated by it (Terraria's RGB→PERKEY alternation is honoured). Both lanes are always emitted, identical frames are skipped (250 ms keep-alive) | MATCH for state; emit is unconditional by design |
| `LogiLedSetLighting` | 0-100 % per channel; single-colour devices use max channel; RGB scaled to user brightness | Fills the targeted families (keyboard / mouse / mousepad / headset / speaker) | PARTIAL (no brightness rule) |
| `LogiLedSaveCurrentLighting` / `RestoreLighting` | Snapshot and restore all devices (per key on per-key) | In-memory snapshot of kb/mouse/pad/headset/speaker | MATCH |
| `LogiLedSetLightingForTargetZone` | Zonal devices only; zone ids per device (keyboard G213: 0 all,1 left,2 centre,3 right,4 arrows,5 numpad; mouse G900/G903: 0 DPI,1 logo; G303: 0 side,1 logo; G403/G703: 0 wheel,1 logo; PRO mouse 0; POWERPLAY 0 logo; headset G633/G933: 0 logo,1 back; speaker G560: 0 FL,1 FR,2 RL,3 RR) | Ignores zone id; keyboard fills whole grid, other types set one colour | PARTIAL (all zones collapsed per device class) |

## 4. Per-key lighting

| Function | Official | Ours | Status |
|---|---|---|---|
| `KeyName` enum | 115 values, Set-1 scancodes with `0x100` extended, G keys `0xFFF1-9`, `G_LOGO 0xFFFF1`, `G_BADGE 0xFFFF2` | Identical (+ `ISO_BACKSLASH 0x56`, `ISO_TILDE 0x5D` from RGB.NET/Aurora) | MATCH |
| 21x6 bitmap layout | Cell = byte offset / 4; table in SDK PDF (ESC 0 ... NUM_PERIOD 124) | Table derived from official doc and Aurora's `BITLOC_*` | MATCH for US layout |
| `LogiLedSetLightingForKeyWithKeyName` | Per-key colour, 0-100 % | Sets one cell; unmapped keys ignored | MATCH |
| `...WithScanCode` | Key scancode | Treated as `KeyName` (same value space) | MATCH |
| `...WithHidCode` | USB HID usage id | Treated as scancode | DIFFERENT (HID usage ids differ from scancodes) |
| `...WithQuartzCode` | macOS key code | Treated as scancode | DIFFERENT (Windows games do not use it) |
| `LogiLedSetLightingFromBitmap` | 504 bytes BGRA (21x6x4); alpha 0 = leave key unchanged; shorter buffer paints a prefix and blacks the rest; longer ignored | Alpha 0 skipped, excluded keys skipped; always reads 504 bytes | PARTIAL (cannot detect short buffers) |
| `LogiLedExcludeKeysFromBitmap` | List of `KeyName` ignored by bitmap writes | Replaced list per call | MATCH |
| `LogiLedSaveLightingForKey` / `RestoreLightingForKey` | Per-key snapshot | Per-cell snapshot | MATCH |
| G-keys, logo, badge | Separate lighting zones on supporting keyboards | Not in 21x6 lattice; ignored | MISSING (could route to Keypad / extra cells) |
| Non-US layouts | Bitmap cell positions differ for ISO/JIS | ISO cells 75/85 only | PARTIAL |

## 5. Effects

| Function | Official | Ours | Status |
|---|---|---|---|
| `LogiLedFlashLighting` | Saves lighting, flashes colour/off every interval for duration (0 = infinite), restores; returns false if another effect is running | Worker thread, full period = 2 x interval, restore on end, false if running | PARTIAL (period semantics undocumented) |
| `LogiLedPulseLighting` | Same but pulsing | Triangle fade 0 to colour to 0 | PARTIAL (curve unknown) |
| `LogiLedStopEffects` | Stops all preset effects | Stops lighting-wide and per-key effects, restores | MATCH |
| `LogiLedFlashSingleKey` | Alternates colour and black every interval for duration | Same | PARTIAL (period semantics) |
| `LogiLedPulseSingleKey` | Start to finish colour over duration; infinite loops | One-way lerp or triangle loop; final colour held | PARTIAL |
| `LogiLedStopEffectsOnKey` | Stops effect on key | Restores saved key colour | MATCH |

## 6. Config options

| Function | Official | Ours | Status |
|---|---|---|---|
| `LogiLedGetConfigOption*` / `SetConfigOptionLabel` | Create an entry in LGS applet view; return stored user value else default; always true unless bad params | Returns true, default untouched | MATCH (user values never present) |
| Future | Games may read user-set colours/thresholds; could be surfaced in the plugin UI | Not exposed | MISSING (enhancement) |

## 7. Effect intent (what a 3D remix can use)

What games express through this API that the plugin currently flattens:

- Whole-device colour (`SetLighting`) = "ambient/state colour".
- Flash / pulse with duration + interval = **alerts** (low health, damage). We re-create the timing but send flattened frames; a remix could treat these as events and drive a room-wide animation instead.
- Per-key writes = HUD-like elements (health keys, ability keys, WASD highlight).
- Bitmap = full 21x6 animation lane (most "authored" content).
- Zones = headset/speaker/mouse accents, currently one colour per class.

## 8. Test games

- Terraria (uses the Logitech SDK; check exe architecture before choosing x86/x64 shim).
- See `lightsync_games.txt` for the broader list.

## 9. Top gaps (priority order)

1. Per-zone state for keyboard (G213), mouse, headset and speaker zones.
2. ~~Verify the key cells~~ Done: every cell in `KeyNameToBitmapIndex` matches the 21x6 grid printed in the official SDK documentation (row 0: ESC, F1-F12, PRINT, SCROLL, PAUSE at cells 0-15; ENTER col 13, arrows cols 15-17, numpad cols 17-20, SPACE col 5, R ALT col 11).
3. Skip keys with an active per-key effect when bitmap / SetKeyColor writes arrive.
4. Route G-keys / logo / badge to the keypad or extra cells.
5. Resolve flash/pulse period semantics by observing real G HUB behaviour or a game.
6. `LogiLedGetSdkVersion` value check against games that compare it.
7. Optional: use `LogiLedInitWithName` for the banner/profile name.
8. Short-buffer bitmap handling (needs buffer-size hint; probably unobtainable).
9. HID-code mapping table.
10. Expose config options in the plugin UI.
