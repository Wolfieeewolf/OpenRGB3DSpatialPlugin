# Supported games

Game wrappers let games that drive lighting through a vendor SDK (amBX, Razer Chroma,
Logitech, Alienware LightFX, Corsair iCUE) light your whole room through OpenRGB 3D Spatial.

**How to use:** download `game-wrappers.zip` from the release (or build it with
`build_shims.ps1`), copy the files named below into the game's folder (the one with the
game's `.exe`), turn on OpenRGB's SDK server, and add the **Game wrapper capture** effect.
Keep a copy of any file you replace so you can put the game back to stock.

`x86` = 32-bit game, `x64` = 64-bit game. If you're not sure, try `x86` for games from
before about 2012.

- **Tested**: played with the wrapper; lights (and fans/rumble where noted) confirmed.
- **Should work**: talks to the SDK the same way as a tested game; not played yet.

Tested a game? Open an issue or PR with the game, the files you used and what worked.

## amBX

Lights, plus fans and rumble if you have amBX kit (fans and rumble need OpenRGB with amBX
fan/rumble support; without it, lights still work).

### Tested

| Game | Files (from `ambx/x86/`) | Lights | Fans / rumble |
|---|---|---|---|
| Brothers in Arms: Hell's Highway | `winmm.dll` beside `biahh.exe` | yes | yes |
| TOCA Race Driver 3 | `winmm.dll` | yes | yes |
| Far Cry 2 | `winmm.dll` beside `FarCry2.exe` | yes | yes |
| Overlord (patch 1.4) | `winmm.dll` | yes | yes |
| Supreme Commander (patch 1.1.3280) | `winmm.dll` | yes | yes |
| DEFCON (amBX build) | `winmm.dll` | yes | game sends lights only |
| Operation Flashpoint: Dragon Rising | `ambxrt.dll` (replaces the game's own) | yes | yes |
| amBX Defender | `amBXLink.dll` | yes | yes |
| amOEBA | `amBXLink.dll` | yes | not checked |
| amBX Illuminate | `amBXLink.dll` | yes | n/a |
| Metamorphabet (our mod) | everything in `ambx/metamorphabet/`, see below | yes | yes |

**Metamorphabet:** copy `dinput8.dll` and the `amBX` folder beside `Metamorphabet.exe`, then
run `python patch_metamorphabet.py` (needs Python 3) to add the light hooks to your own copy
of the game. It keeps the original file as `.orig`.

### Should work

Same route as a tested game (`winmm.dll` unless noted):

- Overlord: Raising Hell
- Project Torque (online servers are gone)
- Far Cry (2004) with the amBX Mod 1.0.5
- Doom 3 with the amBX Mod 1.0.1
- Enemy Territory: Quake Wars with the amBX Mod 1.0.2
- Unreal Tournament 2004 with amBX 1.1.0 beta
- Clive Barker's Jericho, Multiwinia, Legendary, Turning Point: Fall of Liberty,
  Tom Clancy's EndWar, H.A.W.X., Age of Conan, Broken Sword: The Angel of Death,
  Ship Simulator 2008, Rail Simulator (not checked which file each loads; start with
  `winmm.dll`, then `ambxrt.dll`)

Not supported yet: amBX Gaming FXGen titles (Crysis, CoD4, Assassin's Creed and others).
Full amBX notes: [`Documentation/AMBX_GAMES.md`](../../Documentation/AMBX_GAMES.md).

## Razer Chroma

Copy `RzChromaSDK64.dll` (`razer/x64/`) or `RzChromaSDK.dll` (`razer/x86/`) beside the
game's exe. Some games also check that the Chroma SDK is switched on in the registry
(`HKLM\SOFTWARE\WOW6432Node\Razer Chroma SDK`, `Enable` = 1).

### Tested

| Game | File |
|---|---|
| DOOM (2016) | x64 |
| DubWars | x64 |
| Cat Quest | x86 |
| Cat Quest II | x86 |

### Should work

Games on Razer's Chroma Workshop list that load `RzChromaSDK*.dll` themselves (see
[`razer/chroma_workshop_games.txt`](razer/chroma_workshop_games.txt)). Games that only work
through Razer Synapse plugins won't.

## Logitech LED (Lightsync)

Copy `LogitechLed.dll` from `logitech/x64/` or `logitech/x86/` beside the exe. Some games
load it as `LogitechLedEnginesWrapper.dll`: copy it again under that name.

### Tested

| Game | File |
|---|---|
| Terraria | x86 |

### Should work

Games that ship `LogitechLed*.dll` (see [`logitech/lightsync_games.txt`](logitech/lightsync_games.txt)).

## Alienware LightFX

Copy `LightFX.dll` from `lightfx/x64/` or `lightfx/x86/` beside the exe.

### Tested

| Game | File |
|---|---|
| Race the Sun | x86 |

### Should work

Games that ship `LightFX.dll` (see [`lightfx/lightfx_games.txt`](lightfx/lightfx_games.txt)).

## Corsair iCUE (CgSDK)

Copy `CgSDK.x64_2015.dll` or `CgSDK.x64_2017.dll` (`icue/x64/`), whichever name the game
ships, over the game's own copy.

### Tested

| Game | File |
|---|---|
| Chernobylite | `CgSDK.x64_2017.dll` |

### Should work

Far Cry 5, Far Cry New Dawn, Metro Exodus, The Division 2 (these ship `CgSDK.x64_2015.dll`).

## SteelSeries GameSense (Counter-Strike 2)

No DLL: press **Install** on the Setup tab of Game wrapper capture (or copy
`gamesense/gamestate_integration_openrgb.cfg` into CS2's `game\csgo\cfg\` folder).
Status: **should work** (not played yet).

## Not supported yet

MSI Ambient Link.
