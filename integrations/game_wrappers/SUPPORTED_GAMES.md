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
| Tom Clancy's H.A.W.X. | `winmm.dll` | yes | yes |
| Medal of Honor: Airborne (Steam) | `winmm.dll` and `ambx_kit` beside `MOHA.exe` | from the picture | yes, from its kit |
| amBX Defender | `winmm.dll` beside `amBX Defender.exe` (retest) | yes | yes |
| amOEBA | `winmm.dll` beside `amOEBA.exe` (retest) | yes | not checked |
| amBX Illuminate | `winmm.dll` beside `Illuminate.exe` (retest) | yes | n/a |
| Metamorphabet (our mod) | everything in its folder, see below | yes | yes |

**Metamorphabet:** close the game, copy `dinput8.dll` and the `amBX` folder beside `Metamorphabet.exe`, then
run `python patch_metamorphabet.py` there to add the light hooks to your own copy of the game.
It needs Python 3, Java and the free [JPEXS](https://github.com/jindrapetrik/jpexs-decompiler/releases)
Flash tool. It keeps the original file as `.orig`; `--restore` puts it back. When you update the
mod, copy all of it and run the script again: the `dinput8.dll`, the `amBX` folder and the
patched game belong together. The effects are plain text (`amBX\fx\<letter>.fx`) and are read
again when you save them, even while the game runs.

### Should work

Every amBX game uses the same `winmm.dll`:

- Overlord: Raising Hell
- Project Torque (online servers are gone)
- Far Cry (2004) with the amBX Mod 1.0.5
- Doom 3 with the amBX Mod 1.0.1
- Enemy Territory: Quake Wars with the amBX Mod 1.0.2
- Unreal Tournament 2004 with amBX 1.1.0 beta
- Clive Barker's Jericho, Multiwinia, Legendary, Turning Point: Fall of Liberty,
  Tom Clancy's EndWar, Age of Conan, Broken Sword: The Angel of Death,
  Ship Simulator 2008, Rail Simulator

### Games with a kit

A kit is a small `ambx_kit` folder beside `winmm.dll` that knows one game: its hits, jumps,
landings and so on become wind, rumble and light. The `.fx` file inside is plain text you can
edit. Each kit knows one version of its game; with another version the game still plays with
the standard effects.

| Game | What the kit adds | Status |
|---|---|---|
| Medal of Honor: Airborne (Steam) | plane ride, jump, parachute, shots, hits by side, distance and height, cutscene shakes, explosions and planes, menu and logo; a shot of its own for every gun, reloads, bolt action and the Garand's ping (not played yet) | Tested |
| Oblivion | hits, swings, spells, falls, sneaking, riding | not played yet |
| Assassin's Creed | jumps, leaps of faith, sprinting, assassinations, throwing knives, eagle vision, riding | not played yet |

### Games with no lighting of their own

The same `winmm.dll` (32-bit or 64-bit) lights the room from the game's picture and passes on
the game's controller rumble. **Single-player games only: never use it in an online game or one
with anti-cheat.** The 64-bit file does not read DirectX 12 or Vulkan games yet.

Full amBX notes: [`Documentation/AMBX_GAMES.md`](../../Documentation/AMBX_GAMES.md).

## Razer Chroma

Copy `RzChromaSDK64.dll` (64-bit games) or `RzChromaSDK.dll` (32-bit games) beside the
game's exe. Newer Unity games may load `RzChromatic*.dll` instead; it is in the same
folder. Some games also check that the Chroma SDK is switched on in the registry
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

Copy `LightFX.dll` (32-bit or 64-bit) beside the exe. All 27 LightFX positions work; how many
a game uses is up to the game, and some send one colour for the whole room.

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
