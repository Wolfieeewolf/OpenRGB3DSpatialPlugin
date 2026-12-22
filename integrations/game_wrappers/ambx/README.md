# Philips amBX wrapper

Games keep talking amBX; our files send the lights (and fan / rumble) to the plugin over
OpenRGB's SDK server. No Philips hardware, software or drivers needed: our file does all the work beside the game.

```
amBX game  →  our DLL beside the game  →  OpenRGB SDK :6742  →  Game wrapper capture
```

## Use

1. Get the `Game_Wrappers_Windows` zip from the release (or run `..\build_shims.ps1`).
2. Copy `winmm.dll` from `Tested games/<your game>/` (or `Other games/amBX (32-bit games)/`)
   beside the game's exe. One file for every amBX game; the game's own files stay as they are.
   Game list: [`SUPPORTED_GAMES.md`](../SUPPORTED_GAMES.md).
3. Turn on OpenRGB's SDK server, add **Game wrapper capture**, and place the amBX lights
   on the **Lights** tab. The **Live** tab shows the feed when the game sends.

To put a game back to stock, delete `winmm.dll`.

`ambx_play.exe` plays an amBX script file to the plugin, for checking your layout without
a game: `ambx_play --udp --seconds 30 "file.amBX_bn"`.

## Build (Win32 only)

```powershell
foreach ($p in 'ambx_com','player') {
  cmake -S integrations/game_wrappers/ambx/$p -B integrations/game_wrappers/ambx/$p/build32 -A Win32
  cmake --build integrations/game_wrappers/ambx/$p/build32 --config Release
}
```

`winmm.dll` and `ambx_play.exe` land under each `build32/bin/Release/`.

## Wire (keep in sync with the plugin)

- Lights: 3×3×3 cube → 9×3 Keyboard DeviceGrid (`frame_type=2`), source `amBX`.
- Fan / rumble: AmbxAux (`frame_type=3`: 9×(fan, rumble, speed), then 9 waveform ids).
- Capture log: `%TEMP%\openrgb_gw_capture_*.log` (`OPENRGB_GW_CAPTURE=full|sampled|0`).

No Philips DLLs, game files or key tables are in this repo; anything a game needs is read
from the user's own copy at run time.
