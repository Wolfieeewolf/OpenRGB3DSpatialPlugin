# Game wrappers

Some games light keyboards and other gear through a vendor's lighting system: amBX, Razer
Chroma, Logitech, Alienware LightFX or Corsair iCUE. The game's makers designed those scenes
for the game. A game wrapper lets the game keep doing that, but the colours (and amBX wind and
rumble) go to OpenRGB 3D Spatial instead, which plays them across your whole room.

A wrapper is one small file you copy into the game's folder. Nothing else in the game folder
changes, and no vendor software is needed.

Wrappers are for games that **send their own lighting**. Games that only report what is
happening (health, speed, a bomb planted) and leave the lighting to us are **game
integrations**, a separate area (the Minecraft mod is one; Counter-Strike 2 will be another).

## Set up

1. Download `OpenRGB3DSpatial_<version>_Game_Wrappers_Windows.zip` from the release and unzip it.
   `READ ME FIRST.txt` inside has these steps too.
2. Open `Tested games`, find your game, and copy everything in its folder into the game's
   folder (the one with the game's `.exe`). Not listed? Use `Other games` (see
   [`SUPPORTED_GAMES.md`](../integrations/game_wrappers/SUPPORTED_GAMES.md)). Keep a copy of
   any file you replace, so you can put the game back to stock.
3. In OpenRGB, turn on the **SDK Server** (SDK Server tab). Wrappers reach the plugin through it.
4. In the plugin, add **Game → Game Wrappers → Game wrapper capture** to the effect stack.
5. Start the game. The panel shows it by itself.

To remove a wrapper, delete the file (or put back the copy you kept).

**Linux (Steam Proton or Wine), untested:** the same files work under Proton or Wine and reach
OpenRGB on Linux. For amBX games, add `WINEDLLOVERRIDES="winmm=n,b" %command%` to the game's
Steam launch options so Proton uses our `winmm.dll`. Other systems need nothing extra. macOS
(CrossOver, Whisky) should work the same way, also untested.

## The panel

At the top, a banner shows the running game: its name and art (taken from Steam, Game Pass or
the game's own files on this PC; nothing is downloaded), which lighting system it uses, and
whether it is sending. If OpenRGB's SDK server is off, the banner says so.

| Tab | What it's for |
|---|---|
| **Live** | What the game shows right now: the amBX room view (top, middle and bottom rings), or one card per game channel (keyboard, mouse, headset...). The **Signal** card underneath shows how cleanly and how often the game sends. |
| **Lights** | Which of your lights show the game. **Set up lights for** picks a system, so you can set this up before playing. |
| **Feel** | amBX wind and rumble, left and right, and your amBX kit's fans and wrist rumbler. |
| **Setup** | How a game reaches your lights, and which system wins when a game can use two. |

The panel opens on Live, and switches to Live when a game starts.

### amBX games

amBX games light the room by direction (north, north-east... and centre) and height. Every
placed light takes the colour of where it sits. On the Lights tab each light can be **pinned**
to one direction, **left out** of amBX games, or **dimmed**. Pins are kept per light and only
apply to amBX games.

### Other games: the game map

Razer and Logitech games send colours made for each device; iCUE games send one
"game moment" for the whole game. Only the devices that system's games light get a card:

- Razer: keyboard, mouse, mousepad, headset, keypad, Chroma Link.
- Logitech: keyboard, mouse, mousepad, headset, G-keys and logo, speakers.
- iCUE: one card.

LightFX games light 27 positions in the room instead, see below.

For the others, each card has a light dropdown; **+** adds another, so one channel can go to
two keyboards or several strips. Dropdowns list your placed lights and parts of the room (whole
room, desk, floor, ceiling, left, right). Chroma Link is five colours (link 1 is the base
colour), and each gets its own dropdowns.

- New games start with your own devices: keyboards, mice, mouse mats, headsets, keypads and speakers
  each show their own channel, by the type OpenRGB gives them (a custom controller made of mixed
  parts goes by its category). A channel you have no device for is off. iCUE games send one colour,
  so it goes to all of these. Whatever you set yourself stays; **Reset** brings the defaults back.
- **Chroma Link** (extra Razer lights such as strips and cases) starts off.
- **Brighter colour wins where channels overlap** decides what a light shows when two
  channels reach it.
- The map is kept for each game. **Save your OpenRGB profile** to keep changes after a restart. **Starting points** gives
  ready-made maps; you can also copy another game's map or reset this one.

### Games with a kit, and games with no lighting

Some games never had lighting, or had very little. The amBX `winmm.dll` helps there too: it
lights the room from the game's picture and passes on the game's controller rumble. A **kit**
(an `ambx_kit` folder beside `winmm.dll`) goes further for one game: it knows when you are hit
and from where, when you jump, land or reload. In Medal of Honor: Airborne every gun
kicks in its own way, mostly in the right rumbler (the trigger hand), and a magazine change is
felt in the left.

The `.fx` file in the kit is plain text, with its format explained at the top. Change it, save,
and start the game again. A dev copy of the wrapper lists mistakes in its log as `kit.fx`.

Use these in **single-player games only**, never in online games or ones with anti-cheat.

### Alienware LightFX: positions

LightFX games light places, not devices. The Live tab shows them the way the LightFX SDK names
them: three pictures (front, middle, rear), each with upper / middle / lower rows and left /
center / right columns. **Front** is the side nearest you, **rear** the wall ahead. Lights follow
by where they stand; on the Lights tab you can pin one to a position, dim it or turn it off.

### Two systems in one game

If a game can talk to two systems and you installed both wrappers, choose the one to use on
the Setup tab. Otherwise the system that is already sending keeps the room.

## When it doesn't light

- **SDK server off:** the banner says so. Turn it on in OpenRGB's SDK Server tab.
- **Nothing on Live:** check the file is beside the game's `.exe`, and the right one for a
  32-bit (`x86`) or 64-bit (`x64`) game.
- **Live shows colours but your lights stay dark:** choose lights for the channel (Lights tab);
  only placed keyboards, mice, mats, headsets, keypads and speakers are chosen for you.

---

## For developers

Code: one folder per vendor under `integrations/game_wrappers/<vendor>/`, so changing one
vendor can't break another. Only `common/` (wire format, SDK client, capture log) and the
plugin's capture effect are shared. Build all wrappers with
`pwsh integrations/game_wrappers/build_shims.ps1` → `out/game-wrappers.zip` (CI does the same).
`-Dev` builds the dev copy that logs, into `out-dev/`; never give that one to users.

### Path

```
Game → vendor wrapper DLL beside it → OpenRGB SDK server :6742 (plugin packet 12, sent on a worker thread)
     → GameLightingBridge::IngestFrame → Game wrapper capture → your devices
Game exit / UnInit → packet 13 (or the in-plugin session monitor) → GameLightingBridge::ClearSnapshot
Tools → packet 11 → read back the same snapshot
```

- Everything goes through OpenRGB's SDK server; no second server or side channel. Wrappers
  never call `UpdateLEDs`: that skips the room mapping and can't carry amBX wind and rumble.
- Nothing slow in `DllMain`; the game thread never waits on the network.
- **Session end:** while the effect is loaded, `GameWrapperSessionMonitor` watches the exes
  in [`common/gw_session_catalog.txt`](../integrations/game_wrappers/common/gw_session_catalog.txt)
  (also built into the plugin) and clears the room when the game exits. Pauses keep the last
  frame until then.
- **One owner at a time:** the source that is sending keeps the room; another takes over
  after about 200 ms of silence, unless the per-game preferred system says otherwise.
- **Placed lights** are keyed by `name@location`, so custom controllers work: a keyboard inside
  one is sampled through its own device.
- The room overlay in the 3D view shows the room-wide colour only; per-key detail is on the
  LEDs.

### Wire format (GW01)

Defined in `engines/game/Game/GameLightingFormat.h`; keep `common/gw_udp_emit.*` in step.

| `frame_type` | Size | Meaning |
|---|---|---|
| `2` DeviceGrid | 45 B + `rows*cols*3` | One device's grid, RGB888 row-major (amBX and LightFX: 3×3×3 positions as 9×3) |
| `3` AmbxAux | 45 B + 27 B + 9 B | amBX wind and rumble: 9 × (fan, rumble, speed), then 9 rumble waveform ids |
| `4` SemanticCue | 129 B + `active_count×44` | iCUE: the named game moment that wins, the active set, an optional colour |

Device slots: Keyboard 0, Mouse 1, Mousepad 2 (OpenRGB `DEVICE_TYPE_MOUSEMAT`), Headset 3,
Keypad 4, ChromaLink 5, Speaker 6 (Logitech speaker zones). `source` is 24 bytes:
`amBX:<exe>`, bare exe (Razer), `logi:<exe>`, `lfx:<exe>`, `cg:<exe>`; long exe names are cut,
and saved maps use the cut name.

iCUE games name what is happening (Chernobylite has 16 moments). How each looks comes from a
per-game map in `integrations/game_wrappers/icue/cg_cue_maps/`; a user copy in
`%LOCALAPPDATA%\OpenRGB\cg_cue_maps\<game>.json` wins. Unknown moments use the game's colour.

### Game art

Looked up on this PC only, in order: Steam (`appmanifest_*.acf` → `appcache/librarycache`),
Game Pass (`MicrosoftGame.Config`), GOG (`goggame-<id>.ico`), Epic (manifests; no art), then
the exe's own name and icon. Nothing is downloaded or copied.

### Writing a kit

[`ambx/kits/`](../integrations/game_wrappers/ambx/kits/) holds one folder per game: a small DLL
that finds the game's values and says what happened, and a `.fx` file that says how it feels.
`ambx_kit_api.h` is the whole interface. Anything useful to every game belongs in the wrapper
(`ambx_com/ambx_feel.*`, `ambx_standard_fx.h`), not in a kit. Kits check the exact game build
and stay out if it differs. Hooks are 32-bit only so far.

Tests that need no game: `ambx/tests/` (how to run them is in its `CMakeLists.txt`).

### Finding more Razer games

Look in the game folder for `Corale.Colore.dll` (Unity + Colore), `CChromaEditorLibrary.dll` /
`UnityNativeChromaSDK*`, or a shipped `RzChromaSDK*.dll`. Those load a local Chroma DLL, so our
wrapper works. Games that light only through Synapse's cloud can't be wrapped.

### Log

Only the dev copy logs or reads debug variables; the shipped files have no log code in them. See
[`common/README.md`](../integrations/game_wrappers/common/README.md).

### Not yet

- MSI Ambient Link: no wrapper yet (needs a game to study).
- Playing downloaded vendor lighting profiles on your room (after the live wrappers are done).
- A "remix" option that adds 3D room effects on top of a game's own scenes.
