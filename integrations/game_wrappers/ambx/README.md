# Philips amBX wrapper

Games keep talking amBX; our files send the lights (and fan / rumble) to the plugin over
OpenRGB's SDK server. No Philips hardware, Full Installer or drivers needed.

```
amBX game  →  our DLL beside the game  →  OpenRGB SDK :6742  →  Game wrapper capture
```

## Use

1. Get `game-wrappers.zip` from the release (or run `..\build_shims.ps1`).
2. Copy the file for your game from `ambx/x86/` into the game's folder. Which file each
   game needs is in [`SUPPORTED_GAMES.md`](../SUPPORTED_GAMES.md):
   - `winmm.dll`: Hell's Highway, Race Driver 3, Far Cry 2, Overlord, Supreme Commander, DEFCON
   - `ambxrt.dll`: games that ship their own `ambxrt.dll` (keep a copy of theirs)
   - `amBXLink.dll`: amBX Defender, amOEBA, Illuminate
3. Turn on OpenRGB's SDK server, add **Game wrapper capture**, and place the amBX lights
   on the **Lights** tab. The **Live** tab shows the feed when the game sends.

To put a game back to stock, delete our file (or restore the copy you kept).

`ambx_play.exe` plays an amBX script file to the plugin, for checking your layout without
a game: `ambx_play --udp --seconds 30 "file.amBX_bn"`.

## Engine route (PCs with Philips amBX installed)

`ambx_device_client.exe` registers with the stock Philips engine (`amBX_Service.exe`) as
nine compass units (light + fan + rumbler each). Any app that talks to the engine then
reaches OpenRGB with no per-game DLL.

```powershell
ambx_device_client.exe                     # run until Ctrl+C
ambx_device_client.exe --seconds 30 --verbose
```

## Build (Win32 only)

```powershell
foreach ($p in 'ambx_shim','ambx_com','ambx_link') {
  cmake -S integrations/game_wrappers/ambx/$p -B integrations/game_wrappers/ambx/$p/build32 -A Win32
  cmake --build integrations/game_wrappers/ambx/$p/build32 --config Release
}
```

Outputs land under each `build32/bin/Release/`.

## Wire (keep in sync with the plugin)

- Lights: 3×3×3 cube → 9×3 Keyboard DeviceGrid (`frame_type=2`), source `amBX`.
- Fan / rumble: AmbxAux (`frame_type=3`: 9×(fan, rumble, speed), then 9 waveform ids).
- Capture log: `%TEMP%\openrgb_gw_capture_*.log` (`OPENRGB_GW_CAPTURE=full|sampled|0`).

No Philips DLLs, game files or key tables are in this repo; anything a game needs is read
from the user's own copy at run time.
