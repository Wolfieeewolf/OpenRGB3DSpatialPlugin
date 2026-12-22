# Alienware LightFX / AlienFX game wrapper

Games keep calling Dell’s LightFX 2.0 API (`LightFX.dll`); our `LightFX.dll` keeps all **27 positions** of the SDK
apart and sends them to the plugin over OpenRGB SDK `:6742` pkt 12. `LFX_Release` / process exit sends pkt **13**.

This folder is **LightFX-only**. GW01 `source` is `lfx:<GameExe.exe>`. The Live tab shows the positions by the SDK's
own names: **front / middle / rear**, **upper / middle / lower**, **left / center / right**. Your lights follow them by
where they stand in the room; on the Lights tab a light can be pinned to one position. Lights only: LightFX has no
wind or rumble.

Prior art: Aurora `Aurora-LightFXWrapper`, T-Troll alienfx-tools LightFX headers.

## Build shim (Windows)

Many AlienFX-era titles are **32-bit** — build Win32 first:

```powershell
cmake -S integrations/game_wrappers/lightfx/lightfx_shim -B integrations/game_wrappers/lightfx/lightfx_shim/build32 -A Win32
cmake --build integrations/game_wrappers/lightfx/lightfx_shim/build32 --config Release
```

x64 when needed:

```powershell
cmake -S integrations/game_wrappers/lightfx/lightfx_shim -B integrations/game_wrappers/lightfx/lightfx_shim/build -A x64
cmake --build integrations/game_wrappers/lightfx/lightfx_shim/build --config Release
```

Output: **`LightFX.dll`**.

## Install next to a game

Copy `LightFX.dll` (matching the game's bitness) beside the exe; keep any `LightFX.dll` the game ships so you can restore it. See [`../SUPPORTED_GAMES.md`](../SUPPORTED_GAMES.md).

## Position model

Position bit `i` = depth * 9 + height * 3 + side. Depth 0 is **front, the side nearest you**; 2 is rear, the wall ahead.
Height 0 is lower. Side 0 is left.

| API | Behaviour |
|-----|-----------|
| `LFX_Light` / `LFX_ActionColor*` | Set every position in the mask |
| `LFX_SetLightColor` / `LFX_SetLightActionColor*` | Set one of 27 lights: light number = position bit |
| `LFX_Update` | Show what was set |
| `LFX_Reset` | Clears what was set; the lights go dark only if no `LFX_Update` follows |
| Morph | Goes to the second colour over `LFX_SetTiming` ms and stays there |
| Pulse | Goes there and back for as long as it is set |

A position the game never sets, not even with `LFX_ALL`, shows the nearest one it does set, never one from the opposite
side. Many games only light the few places an Alienware PC has, and the rest of the room would stay dark.

Light names are those of an Alienware laptop where one exists ("Keyboard Middle", "Alienware Logo", "Status LEDs"),
because some games pick colours by name.

On the wire: Keyboard grid of 9 rows x 3 columns, row = (2 - height) * 3 + (2 - depth), column = side.

## Log

The DLL users get writes no log and has no debug switches in it. For work on the wrapper, build the
dev copy (`build_shims.ps1 -Dev`, into `out-dev/`): it logs, see [`../common/README.md`](../common/README.md).
Never give a dev copy to users.

## Games

Rough AlienFX/LightFX catalogue (~196 on PCGW). Verify `LightFX.dll` beside the exe before installing. Starter list: [`lightfx_games.txt`](lightfx_games.txt).

## References / compatibility notes

- Aurora-RGB/Aurora-Wrappers and Archomeda/lightfx-extender were used as prior art; both use cdecl (`STDCALL` empty unless `_STDCALL_SUPPORTED`).
- Some games only use LightFX after you enable AlienFX/LightFX in their options (lightfx-extender README).
- Community-reported LightFX games (archived AlienFX DB, unverified): Dying Light (x64), Guild Wars 2, XCOM: Enemy Unknown (Binaries\Win32), The Talos Principle (Bin and Bin\x64), PAYDAY 2, Metro: Last Light, Mass Effect 3, Hotline Miami, The Witcher 1/2, Shadow of Mordor, Serious Sam 3, This War of Mine, Hacknet. "Not compatible": Overwatch, Black Ops 1/2, The Crew, Broforce.
- The archive also lists Overlord II, but its binaries here contain no LightFX strings (only amBX), so treat that entry as unverified.
