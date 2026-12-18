# Corsair iCUE Game Integration (CgSDK)

**Status:** live for Chernobylite (shim + plugin FeedMode::Icue).

## How CgSDK works (vs us)

Real iCUE Game SDK:

1. Game calls `SetGame` / `SetState` / `SetEvent` with **names only** (no LED grids).
2. iCUE picks the highest-priority active name from `priorities.cfg`.
3. Plays the matching `.cueprofile` (authored lighting layers on whichever Corsair devices that profile contains).

The game never says “keyboard only” or “mouse only” — device targeting lives in the profile.

**Our stand-in:**

| Step | iCUE | OpenRGB Spatial |
|------|------|-----------------|
| Cue names + winner | Yes | Shim tracks states/events + priorities → GW01 **SemanticCue (type 4)** |
| `.cueprofile` animation | Yes (stand-in) | Plugin **`CgCueMap`** JSON (`cg_cue_maps/chernobylite.json`) owns palette/anim/zones; shim wash RGB is fallback only |
| Which devices light | Inside cueprofile | **User destination map** (controllers + room bands) |

Wire: shim emits **SemanticCue type 4** (`cg:<exe>`) with winner / kind / priority / active set + wash RGB hint. The plugin loads **`CgCueMap`** for the SetGame name (`:/game_wrappers/cg_cue_maps/<game>.json`, override under `%LOCALAPPDATA%\OpenRGB\cg_cue_maps\`) and plays palette / animation / zone masks onto the **Cue** destination map — **not** the amBX 9×3 compass. Missing map or unknown cue → shim wash or hash palette.

Chernobylite Unreal glue (`CorsairHook_*`) maps to the same **16 `SDKL_*`** cues — no second lighting middleware (no Chroma/Logi/LightFX in that install). Catalogue: [`chernobylite_cues.txt`](chernobylite_cues.txt). Map: [`cg_cue_maps/chernobylite.json`](cg_cue_maps/chernobylite.json). Fidelity notes: [`FIDELITY.md`](FIDELITY.md).

Capture log (`%TEMP%\openrgb_gw_capture_*.log`) records every CgSDK call plus `cgsdk.winner` with active name lists. `GetLastError` is not logged (hot path).

## Build

```powershell
cmake -S tools/game_wrappers/icue/cg_shim -B tools/game_wrappers/icue/cg_shim/build -A x64
cmake --build tools/game_wrappers/icue/cg_shim/build --config Release
```

Outputs: `cg_shim/build/bin/Release/CgSDK.x64_2015.dll` and `CgSDK.x64_2017.dll`.

## Install (Chernobylite on this PC)

Chernobylite ships `CgSDK.x64_2017.dll` under the Unreal plugin tree (not next to the exe):

```powershell
.\tools\game_wrappers\icue\install_icue_shim.ps1 `
  -DllDir "D:\Steam\steamapps\common\Chernobylite\ChernobylGame\Plugins\CgSDK\Binaries\CgSDKLibrary\Win64"
```

Or point at the game exe and let the script search:

```powershell
.\tools\game_wrappers\icue\install_icue_shim.ps1 -GameExePath "D:\Steam\steamapps\common\Chernobylite\Chernobylite.exe"
```

`-Uninstall` restores `CgSDK_orig.x64_*.dll`. OpenRGB SDK server (:6742) + Game wrapper capture effect required. Assign Cue destinations (or Template → Cue → whole room) or lights stay dark.

## Test titles

| Game | DLL | Notes |
|------|-----|--------|
| Chernobylite | `CgSDK.x64_2017.dll` | Confirmed on this Steam library |
| Far Cry 5 / New Dawn, Metro Exodus, Division 2 | `CgSDK.x64_2015.dll` (typical) | Not installed here |

No `ProgramData\Corsair\...\GameSdkEffects` packs on this machine — shim seeds builtin Chernobylite priorities when `priorities.cfg` is missing.

## Do not

- Copy Corsair `.cueprofile` packs into the repo.
- Run another wrapper for the same game (Chroma + iCUE on one title).
- Put iCUE code under `razer/`, `logitech/`, or `common/` without saying so in `Documentation/AGENT_HANDOFF.md`.
