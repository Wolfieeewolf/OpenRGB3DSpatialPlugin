# Supported games

Game wrappers let games that drive lighting through a vendor SDK (amBX, Razer Chroma,
Logitech, Alienware LightFX, Corsair iCUE) light your whole room through OpenRGB 3D Spatial.

**How to use:** download the `Game_Wrappers_Windows` zip from the release and open `READ ME FIRST.txt`
inside. Each tested game has its own folder under `Tested games/`: copy everything in it into
the game's folder (the one with the game's `.exe`). Games not tested yet use the files in
`Other games/<system> (32-bit or 64-bit games)/`. Turn on OpenRGB's SDK server and add the
**Game wrapper capture** effect. Keep a copy of any file you replace so you can put the game
back to stock.

`x86` = 32-bit game, `x64` = 64-bit game. Most games from before about 2012 are 32-bit.

- **Tested**: played with the wrapper; lights (and fans/rumble where noted) confirmed.
- **Should work**: talks to the SDK the same way as a tested game; not played yet.

Tested a game? Open an issue or PR with the game, the files you used and what worked.

## amBX

Lights, plus fans and rumble if you have amBX kit (fans and rumble need OpenRGB with amBX
fan/rumble support; without it, lights still work).

### Tested

| Game | File | Lights | Fans / rumble |
|---|---|---|---|
| Brothers in Arms: Hell's Highway | `winmm.dll` beside `biahh.exe` | yes | yes |
| TOCA Race Driver 3 | `winmm.dll` | yes | yes |
| Far Cry 2 | `winmm.dll` beside `FarCry2.exe` | yes | yes |
| Overlord (patch 1.4) | `winmm.dll` | yes | yes |
| Supreme Commander (patch 1.1.3280) | `winmm.dll` | yes | yes |
| DEFCON (amBX build) | `winmm.dll` | yes | game sends lights only |
| Operation Flashpoint: Dragon Rising | `winmm.dll` (retest: was tested with an older file) | yes | yes |
| amBX Defender | `winmm.dll` beside `amBX Defender.exe` (retest) | yes | yes |
| amOEBA | `winmm.dll` beside `amOEBA.exe` (retest) | yes | not checked |
| amBX Illuminate | `winmm.dll` beside `Illuminate.exe` (retest) | yes | n/a |
| Metamorphabet (our mod) | everything in its folder, see below | yes | yes |

**Metamorphabet:** copy `dinput8.dll` and the `amBX` folder beside `Metamorphabet.exe`, then
run `python patch_metamorphabet.py` (needs Python 3) to add the light hooks to your own copy
of the game. It keeps the original file as `.orig`.

### Should work

Every amBX game uses the same `winmm.dll`:

- Overlord: Raising Hell
- Project Torque (online servers are gone)
- Far Cry (2004) with the amBX Mod 1.0.5
- Doom 3 with the amBX Mod 1.0.1
- Enemy Territory: Quake Wars with the amBX Mod 1.0.2
- Unreal Tournament 2004 with amBX 1.1.0 beta
- Clive Barker's Jericho, Multiwinia, Legendary, Turning Point: Fall of Liberty,
  Tom Clancy's EndWar, H.A.W.X., Age of Conan, Broken Sword: The Angel of Death,
  Ship Simulator 2008, Rail Simulator

Not supported yet: amBX Gaming FXGen titles (Crysis, CoD4, Assassin's Creed and others).
Full amBX notes: [`Documentation/AMBX_GAMES.md`](../../Documentation/AMBX_GAMES.md).

## Razer Chroma

Copy `RzChromaSDK64.dll` (64-bit games) or `RzChromaSDK.dll` (32-bit games) beside the
game's exe. Newer Unity games may load `RzChromatic*.dll` instead; it is in the same folder. Some games also check that the Chroma SDK is switched on in the registry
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

Copy `LogitechLed.dll` and `LogitechLedEnginesWrapper.dll` (the same file under the two
names games look for) beside the exe.

### Tested

| Game | File |
|---|---|
| Terraria | x86 |

### Should work

Games that ship `LogitechLed*.dll` (see [`logitech/lightsync_games.txt`](logitech/lightsync_games.txt)).

## Alienware LightFX

Copy `LightFX.dll` (32-bit or 64-bit) beside the exe.

### Tested

| Game | File |
|---|---|
| Race the Sun | x86 |

### Should work

Games that ship `LightFX.dll` (see [`lightfx/lightfx_games.txt`](lightfx/lightfx_games.txt)).

## Corsair iCUE (CgSDK)

Copy `CgSDK.x64_2015.dll` or `CgSDK.x64_2017.dll`, whichever name the game
ships, over the game's own copy.

### Tested

| Game | File |
|---|---|
| Chernobylite | `CgSDK.x64_2017.dll` |

### Should work

Far Cry 5, Far Cry New Dawn, Metro Exodus, The Division 2 (these ship `CgSDK.x64_2015.dll`).

## Not supported yet

- MSI Ambient Link games (no wrapper yet).
- Counter-Strike 2: it sends game state rather than lighting, so it moves to the coming Game
  integrations area.
