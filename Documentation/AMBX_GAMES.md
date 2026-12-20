# amBX games

Games that talk to amBX, and how far the OpenRGB wrapper gets with each. The
wrapper is one `winmm.dll` placed beside the game's exe (see
[GAME_WRAPPERS.md](GAME_WRAPPERS.md)). amBX games send lights, and some also
send fans (air) and rumble; the wrapper passes all three to Spatial.

On a PC with the Philips amBX software installed, the better route is the engine
client (`ambx_device_client.exe`, see the amBX wrapper README). It registers OpenRGB
as an amBX device with Philips' own engine, so every amBX game needs no file beside
it. With it, Hell's Highway, Overlord, Supreme Commander, amOEBA, Defender,
Illuminate and the amBX demo movies all worked, and better than through `winmm.dll`
(amOEBA's flashing went away). `winmm.dll` stays the route for PCs without Philips amBX.

Status key:

- **Tested**: played here, lights (and fans/rumble where noted) confirmed in logs.
- **Should work**: talks to amBX the same way as a tested game; not played yet.
- **Unknown**: listed as amBX-enabled, not checked yet.

## Native amBX games

| Game | Year | Status | What the logs show |
|---|---|---|---|
| Brothers in Arms: Hell's Highway | 2008 | Tested | Lights, cutscene lighting; compass mapping (no heights) |
| TOCA Race Driver 3 | 2006 | Tested | Lights, intro videos kept in sync (movie seek/time) |
| Far Cry 2 | 2008 | Tested | Lights, fans, rumble; explosions and hits are directional |
| amBX Defender | 2008 | Tested | Lights and fans (Zinc/Flash, amBX's own game) |
| amOEBA | 2008 | Tested | Lights (Zinc/Flash, amBX's own game) |
| amBX Illuminate | 2008 | Tested | Room lighting colours (Zinc/Flash, amBX's own app; catalog helper `com`, no desktop capture) |
| Overlord | 2007 | Tested (engine route) | v1.4 patch. Lights (fades), fans, rumble (`amBX_hit`) via the Philips engine + `ambx_device_client` |
| Supreme Commander | 2007 | Tested (engine route) | amBX patch 1.1.3280. Works via the Philips engine + `ambx_device_client`; the game itself can crash in `xactengine2_4.dll` (its XACT audio), not in amBX |
| Clive Barker's Jericho | 2007 | Unknown | Setup in the mods folder |
| DEFCON | 2006 | Tested | Lights (the game sends lights only); amBX build in the `1.62` folder, `winmm.dll` |
| Multiwinia | 2008 | Unknown | Lights, air and rumble announced |
| HAWX | 2009 | Unknown | |
| Mass Effect | 2008 | Unknown | |
| Legendary | 2008 | Unknown | |
| Turning Point: Fall of Liberty | 2008 | Unknown | |
| Operation Flashpoint: Dragon Rising | 2009 | Tested | Lights, fans, rumble; `ambxrt.dll` replaces the game's own |
| Broken Sword: The Angel of Death | 2006 | Unknown | |
| Rail Simulator | 2007 | Unknown | |
| Ship Simulator 2008 | 2007 | Unknown | Listed as native in the amBX Control Panel |
| Project Torque | 2008 | Unknown | Listed as native in the amBX Control Panel (online racer, servers long gone) |

## amBX Gaming FXGen games

amBX 2.0's Gaming FXGen adds effects to games that never had amBX built in.
Its Application Manager (`amBXAppMgr.exe`, starts with Windows) injects a
per-game plugin that reads the game's memory and sends amBX effects. Several
games on public amBX lists (Crysis, CoD4, Assassin's Creed, R6 Vegas 2, Age of
Conan) are FXGen games rather than native ones. Status for all of these is
**unknown**: whether the plugin's amBX calls reach the wrapper hasn't been
tested yet.

How it works (FXGen 3.7.1): `amBXFxGen.exe` sets a global window hook
(`LoadLibInterceptor.dll`) that loads a DirectX/OpenGL interceptor into the
game. The interceptor loads the matching `Fx` plugin and creates the amBX COM
object **inside the game process**, the same way native games do. So a game
with the wrapper's `winmm.dll` beside it should get FXGen effects through the
wrapper. Only 32-bit games have per-game plugins; the 64-bit side only does
screen colour and media players, which the 32-bit wrapper doesn't cover.

| Plugin | Game (exe) | Effects named in the plugin |
|---|---|---|
| Fx001 | Oblivion (`Oblivion.exe`) | spell casting (lights + fans), hit, fatigue, sneak |
| Fx002 | Need for Speed Carbon (`nfsc.exe`) | nitro, speed breaker, speedometer |
| Fx003 | Need for Speed (`nfs.exe`) | nitro, speedometer |
| Fx004 | Stranglehold (`Retail-Stranglehold.exe`) | ammo, low health, tequila time, hit |
| Fx005 | Lost Planet (`LostPlanetDX9/DX10.exe`) | shoot, backgrounds |
| Fx006 | Medal of Honor: Airborne (`moha.exe`) | |
| Fx008 | Crysis (`Crysis.exe`) | hit, shoot, nanosuit, vehicle shoot |
| Fx009 | Call of Duty 4 single player (`iw3sp.exe`) | shoot, sprint, hit |
| Fx025 | Guitar Hero III (`GH3.exe`) | note presses, audio colour |
| Fx031 | Command & Conquer 3 (`cnc3game.dat`) | |
| Fx032 | Assassin's Creed (`assassinscreed_dx9/dx10.exe`) | game effects + videos |
| Fx034 | Rainbow Six Vegas 2 (`r6vegas2_game.exe`) | game effects + videos |
| FxMeanColor | CoD4 multiplayer, Age of Conan, The Sims 2 (+ expansions), XIII, Tomb Raider: Legend | screen colour |
| FxMediaPlayer | Winamp, Media Center, MediaPortal, MPC, Zoom Player, iTunes, VLC, QuickTime | screen colour |

## amBX mods

These are the official amBX mods for older games. Doom 3, ETQW and FarCry ship
a game DLL that creates the amBX COM object directly, the same path the wrapper
already serves for Far Cry 2 and TOCA, so they **should work**. The others come
as installers and haven't been opened yet.

| Mod | For | Status |
|---|---|---|
| FarCry amBX Mod 1.0.5 | FarCry (2004) | Should work (`Bin32/CryGame.dll` uses amBX COM) |
| Doom 3 amBX Mod 1.0.1 | Doom 3 | Should work (`gamex86.dll` uses amBX COM) |
| Doom 3 RoE amBX Mod 1.0.1 | Doom 3: Resurrection of Evil | Unknown (installer) |
| ETQW amBX Mod 1.0.2 | Enemy Territory: Quake Wars | Should work (`gamex86.dll` uses amBX COM) |
| Quake 4 amBX Mod 1.0.6 | Quake 4 | Unknown (installer) |
| UT2004 amBX 1.1.0 beta | Unreal Tournament 2004 | Unknown (installer) |
| UT99 amBX Mutator 0.1.0 | Unreal Tournament (1999) | Unknown (installer) |
| amBXMod | Source engine (SDK 2003/2007 games) | Unknown |

## amBX movies

The amBX demo movies (Big Buck Bunny, Elephants Dream, Operation Flashpoint
trailer) are tested: their light track follows the video, including pause and
seek.

## Sources

- [UVList: amBX video games list](https://www.uvlist.net/groups/games-list/ambx)
- [Worthplaying: Codemasters adds amBX support to five titles (2007)](https://www.worthplaying.com/article/2007/7/11/news/43448-codemasters-adds-ambx-support-to-five-titles/)
- [Tech Digest: CES 2007 amBX launch titles](https://www.techdigest.tv/2007/01/ces_2007_philip_3.html)
- [TechRadar: Multiwinia is amBX-enabled](https://www.techradar.com/news/gaming/introversion-s-multiwinia-is-ambx-enabled-434626)
