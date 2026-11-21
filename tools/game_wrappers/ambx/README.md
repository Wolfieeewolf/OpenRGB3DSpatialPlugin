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

Output: **`ambxrt.dll`**.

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
| Fan / rumble / event / movie | Stub + capture-log (no UDP yet) |

Shared wire: [`../common/`](../common/).
