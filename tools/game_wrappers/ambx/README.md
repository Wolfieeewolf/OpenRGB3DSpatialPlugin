# Philips amBX game wrapper

**Product rule:** must work for people with **no amBX hardware** and **no Philips amBX driver / engine install**. We never require the Full Installer, Virtual Test Tool, or USB stack. Capture goes straight to OpenRGB (`GW01` / Game wrapper capture).

| Game pattern | Approach |
|--------------|----------|
| `LoadLibrary("ambxrt.dll")` + `amBXCreateInterface` | Drop-in **`ambxrt.dll` shim** (fake runtime, always `amBX_OK`) |
| Embedded / mod DLL (Hell’s Highway, Doom3 `gamex86`, …) | **Inject + hook** game AmBX APIs; force “available” if the title gates on real install |

Light `setCol` (shim) maps amBX’s **3×3×3 cube** (compass N/NE/…/C × height Top/Mid/Bot) to a **9×3** Keyboard GW01 grid (three stacked 3×3 floor plans), then UDP `:9877`.

This folder is **amBX-only**. Razer / Logitech / iCUE live in sibling folders.

Official SDK (dev only, not shipped): `C:\Program Files (x86)\amBX\amBX SDK (February 2009)\` — headers, `ambxrt.dll`, examples, Test Tool, Virtual amBX, `.chm`. Mirror under `ambx/_ref/sdk2009/` (same bytes; from `F:\Sorted\Software\AmBX\amBX SDK (February 2009).exe`).

## Hell’s Highway

Ships ~177 `.ambx` / `.retr` under `SumacGame\Ambience\`; drives them via Unreal `Engine.AmBXManager` (`InitAmBX`, `PlayEvent`, `SetOverallColour`, `amBXIsAvailable`, …). Runtime is **inside `biahh.exe`** — no `ambxrt` LoadLibrary. Side-by-side shim will not see calls.

**Plan (no drivers):** inject → make availability/init succeed without Philips → hook `SetOverallColour` (+ log events) → GW01.

## Build (Win32 only — amBX is 32-bit)

```powershell
cmake -S tools/game_wrappers/ambx/ambx_shim -B tools/game_wrappers/ambx/ambx_shim/build32 -A Win32
cmake --build tools/game_wrappers/ambx/ambx_shim/build32 --config Release
```

Output: **`ambxrt.dll`** and **`ambx_play.exe`** (in `build32/bin/Release/`).

## Install next to a game

```powershell
.\tools\game_wrappers\ambx\install_ambx_shim.ps1 -GameExePath "D:\path\to\game.exe"
```

Copies `ambxrt.dll` beside the exe (backs up any existing copy to `.openrgb.bak`).

## Capture log

Same as Razer: `%TEMP%\openrgb_gw_capture_<exe>_<pid>.log` and `openrgb_gw_capture_latest.log`. Env `OPENRGB_GW_CAPTURE`: `full` / `sampled` / `0`.

## Design

| amBX | Shim |
|------|------|
| `amBXCreateInterface` | Returns fake `IamBX` (always `amBX_OK`, no Philips install needed) |
| `createLight(loc, height)` + `setCol` + `update` | 9×3 Keyboard DeviceGrid (amBX cube) |
| `createEvent` + `play` / `stop` | Plays the amBX markup through the **player** (below); `stop` retracts the experiences it started |
| `createMovie` + `seek` / `setSuspended` / `setFrozen` | Own player per movie on a movie clock; starts suspended like the SDK; backward seek rebuilds the scene |
| Fan / rumble | Stub + capture-log (no GW01 channel yet); the player renders them per compass cell for later |
| Binary `.amBX_bn` events/movies (SDK Effect Editor output) | Logged as `binary (not played)` — format not decoded yet |

Direct `IamBX_Light` colours win over scene objects of normal level / medium importance or less; anything higher (high/urgent experiences, high importance) paints over them. A render thread (~30 fps) keeps events and movies running for games that never call `update()`.

## amBX markup player (`player/`)

`ambx_player.h/.cpp` — portable C++17 (no Windows, no Qt). Plays the XML-like `<ambx>` language games send to the engine. Philips never documented it; the rules come from the files games ship:

| Markup | Player |
|--------|--------|
| `<media>` → `<fragment>` → `<asset>` / `<effect>` | State library: light `R G B` (0–100), fan `0–100`, rumble `waveform intensity speed loop`, `amBX_fade` + `<parameter>` fade time |
| `<experience>` `<level>` low/normal/high/urgent, `<exclusive>` | Higher level wins a cell; a live exclusive experience mutes lower levels. Same name ⇒ fragments merge (same fragment name replaces) |
| `<object>` `<state>`, `<location>`, `<start_time>`/`<end_time>`/`<duration>`, `<importance>` | Per compass cell the winner is level, then importance (min…max), then newest |
| `<when>after T and before T then …` | Extra states / location inside the object's local time |
| `<repeat><count>N<gap>T</gap></count>` | N plays with gaps; `0` = until retracted |
| `<at_end><retract>` and top-level `<retract>` | Remove experiences / media, or one `<fragment>` of them |

Names may be a `<name>` child or the tag's own text (`<experience>BiAHH<level>…`); tag case and missing closers are tolerated. Fades: moving to a stronger object uses its fade; falling back to a weaker one (e.g. the black background between repeats) uses the outgoing fade so short flashes still pulse. The markup has no heights, so the shim paints all three.

Test from the command line (files must be plain markup — decode scrambled game files first):

```powershell
.\tools\game_wrappers\ambx\ambx_shim\build32\bin\Release\ambx_play.exe PreloadMedia.amBX FXstone.ambx@0.5
.\tools\game_wrappers\ambx\ambx_shim\build32\bin\Release\ambx_play.exe --udp PreloadMedia.amBX Intro.ambx
```

`file@T` submits at T seconds; `--udp` streams in real time to the **Game wrapper capture** effect; `--seconds`, `--fps`, `--quiet`.

**Never commit** game files, decoded game files, SDK files or key tables — the player only ever reads files on the user's own machine.

Shared wire: [`../common/`](../common/).
