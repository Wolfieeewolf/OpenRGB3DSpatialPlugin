# Game wrappers

One small DLL per vendor lighting system, placed beside a game, that sends the game's own
lighting to OpenRGB 3D Spatial over OpenRGB's SDK server. How to use them and how they work:
[`Documentation/GAME_WRAPPERS.md`](../../Documentation/GAME_WRAPPERS.md). Which file goes with
which game: [`SUPPORTED_GAMES.md`](SUPPORTED_GAMES.md).

Users don't build anything: they download the `Game_Wrappers_Windows` zip from a release (the release renames `game-wrappers.zip`).

## Folders

| Folder | System | Status |
|---|---|---|
| [`common/`](common/) | Shared wire format, SDK client, capture log, session catalog | Used by every wrapper |
| [`ambx/`](ambx/) | Philips amBX (one `winmm.dll` for every amBX game) | Working (32-bit) |
| [`razer/`](razer/) | Razer Chroma (`RzChromaSDK*.dll`) | Working |
| [`logitech/`](logitech/) | Logitech LED / Lightsync | Working (Terraria) |
| [`lightfx/`](lightfx/) | Alienware LightFX (`LightFX.dll`) | Working (Race The Sun) |
| [`icue/`](icue/) | Corsair iCUE game SDK (`CgSDK*.dll`) | Working (Chernobylite) |
| [`gamesense/`](gamesense/) | Counter-Strike 2 game state | On hold: moves to the Game integrations area |

Keep each vendor's code inside its own folder; only `common/` and the plugin's capture effect
are shared. Research, test and install-helper files go in the git-ignored `dev/` folder.

## Build

```powershell
pwsh integrations/game_wrappers/build_shims.ps1    # CMake + Visual Studio → out/game-wrappers.zip
```

CI runs the same script (`build-game-wrappers` job). Each vendor folder can also be built on
its own with CMake; see its README.
