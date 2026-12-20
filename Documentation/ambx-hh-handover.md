# Handover: BiA HH amBX → OpenRGB (gameplay gap)

**Date:** 2026-12-15 (UTC+11)  
**Branch context:** `feature/game-wrappers`  
**Primary game:** Brothers in Arms: Hell’s Highway (`biahh.exe`, Steam app **15390**)  
**Install:** `D:\Steam\steamapps\common\Brothers in Arms Hells Highway`

---

## Goal

Route BiA HH amBX lighting through OpenRGB CamBXCOM **local** → GW01 / Spatial.

**User report:** boot / menu / cutscenes working; **gameplay (combat events) not**. Last session they entered FoS, played a bit, then quit cleanly (`Closing by request`) — not a crash that run.

---

## Constraints (user)

- User builds Spatial plugin themselves — **do not** run nmake/qmake/plugin rebuild unless asked.
- Wrapper COM (`ambx_com`) rebuild + copy to `%LOCALAPPDATA%\OpenRGB\ambx\` is OK.
- No git commit / force-push unless asked.
- Launch via `integrations/game_wrappers/ambx/Launch_biahh_openrgb.cmd`.

---

## What works (capture-proven)

| Path | Log tags |
|------|----------|
| CamBXCOM local + HH bootstrap | `hh.bootstrap` (events=115, cinematics=60) |
| `CreateFileW` + `CreateFileA` IAT hooks | `gw.createfile_hook`, `gw.createfile_a_hook` |
| `BinkOpen` → cinematic `.ambx` | `hh.bink` / `hh.bink_enter` → `hh.movie` |
| Boot logos / loading / FoS_Intro | `hh.movie` + `hh.clear` |
| Sticky exclusive cinematic Clear | `hh.clear` before next movie/event |
| Post-load / post-cine inject `menusbg` | `hh.ingame` → `hh.play` `menusbg.ambx` |

Movies light via **CreateFile/Bink side-channel**, not via Engine `createMovie(data,size)` (that slot is almost never called).

### Latest successful boot sample (pid 23004)

Log: `%TEMP%\openrgb_gw_capture_biahh.exe_23004.log`

- `01:40:50` ubisoft / gearbox logos  
- `01:41:10` loading → `01:41:13` `menusbg`  
- Grids kept pumping `menusbg` wash until exit `01:46:22`  
- **Zero** combat `hh.play` / `hh.createEvent` / Events `\*.ambx` CreateFile

Live COM: `%LOCALAPPDATA%\OpenRGB\ambx\amBX_InterfacesCOM.dll` (~215552 bytes).  
Stale copy while game holds lock → use `.openrgb_new`; Launch cmd swaps it in.

---

## What does **not** work

1. **Combat / gameplay `PlayEvent`**  
   Never opens `SumacGame\Ambience\Events\*.ambx` (`us_m1_rifle`, `bulletmiss_*`, `hit`, grenades, orders, …).

2. **Engine script API unused**  
   After `local.ConnectEngine`, almost no Engine slots: no `createLight` (`creates=0`), no `createEvent` / `createMovie` in capture.  
   Handlers for createEvent/Movie exist in COM but are idle.

3. **Implication**  
   Native `PlayEvent` early-outs or never runs → file-based event path never starts. More CreateFile path sniffing alone will not fix combat.

### Root cause found (2026-12-15)

Our COM never handed out an engine. Philips `ApplicationClient1::ConnectEngine` is
`(self, p1, p2, p3, OUT, timeout_ms)`: the engine goes into the **4th** argument
(ambxrt calls it `(app, 0, 0, 0, &eng, timeout)`). `Flat_ConnectEngine` wrote it to
`p1` (always 0), so HH and RD3 got status OK with a NULL engine and never called it.
Every HH/RD3 capture shows the same thing: connect, release App + Core, then no
Engine call ever. `App slot[0]` / `Core slot[0]` are just **Release**, not a handshake.
`Proxy_ConnectEngine` had the same bug (it passed its own out pointer as `p1`).

Real `EngineClient1` layout (Philips `amBX_InterfacesCOM.dll`, object+0x78; ambxrt
builds the whole C API on slot 2):

| Slot | Meaning |
|------|---------|
| 0 | Release(self) |
| 1 | **data**: pointer to a 4-method sub-interface (same on ApplicationClient1[1]) |
| 2 | **Send(data, len, p3, p4, p5, timeout_ms)**: all lights, fans, events, movies as markup; len 0 → OK, NULL data → 2002 |
| 3–11 | unknown (arg counts 4,5,3,2,2,1,1,1,1); logged, return OK |
| 12 | (self) → 0x7D6 |

Fixed in `ambx_com.cpp`: ConnectEngine writes the 4th argument, the local engine
table follows this layout, Send goes to `TrySubmitMarkup`, and unknown slots log
`local.call Engine slot[N]`. Next HH run: look for `engine.send` lines in the
capture. Their `head=` shows what HH sends for combat. If HH sends cinematic markup
over Send as well as through the Bink side channel, there will be duplicates to dedupe.

First run with the fix (pid 24056): 111 sends. At boot, `BiAHH_RT_E` experiences
(~450 bytes) and a 33 KB `biahh_bg` media; in play, ~145-byte sends with `p3=5`
that parse as retract-only (`objs=0`). The "play" half is not identified yet.
Each distinct send body is now written in full to
`%TEMP%\openrgb_ambx_sends_biahh.exe_<pid>.txt`. Removed `hh.clear engine.send`:
it wiped the Bink cutscene lighting whenever HH sent a retract.

Trace run (pid 14060): HH reads every Events\*.ambx/.retr once at boot (327 opens)
and never again. In play it only sends `.retr` retracts (p3=5): StopFiringWeapon,
deathmenu, menus. The matching starts (FireWeapon / PlayEvent) are never sent, and
the in-game amBX Quality option is hidden, so `amBXIsAvailable` is false while
init succeeds. LastAmBXQualityValue.ini is written at exit (3), so quality is not
the gate. No registry/mutex/event/library calls after our DLL loads. Natives:
InitAmBX, amBXIsAvailable, PlayEvent(Always), FireWeapon, StopFiringWeapon,
PlayExplosionEffect, SetRumble, SetWindVector, SetOverallColour/Fade/Fan,
SetAllActiveLights/FansEnabled, Play/Sync/StopMovie, NotifyScene*, NotifyZoom.

Fixed: Ubisoft logo lost to the 150 ms global gap after the boot burst of event
opens; with a live engine, file opens no longer count as event plays.
HH markup uses compass locations only (no heights).

biahh.exe `.text` is encrypted by the Steam wrapper (`.bind` section). We did not
decrypt or dump it. All of this came from the Philips DLLs and ambxrt.

---

## Architecture notes

### COM surface

- CLSID CamBXCOM `{8C779023-…}` → `amBX_InterfacesCOM.dll` (our Win32 build).  
- Mode: `OPENRGB_AMBX_COM=local` (Machine/setx + Launch env).  
- Entry → Core → `RegisterApp(BiAHH)` → `ConnectEngine` → flat IamBX-style table.

### HH asset layout

- Install Ambience:  
  `…\SumacGame\Ambience\{Events,Cinematics,Preload}\`  
- Events catalog: `Events.ini` (~115 names).  
- Cinematics: dir scan (~60).  
- Scrambled HH packs decoded by `AmbxHh` → markup → session player → GW01.

### Documents junctions (created this session)

`C:\Users\wolfi\Documents\My Games\BIA Hells Highway\SumacGame\Ambience\`

- `Events` / `Cinematics` / `Preload` → **junctions** to install dirs  
- Did **not** unlock combat by themselves  

### Quality gate (suspect)

- Options: Off / Low / Medium / High (`ProfileMappings[112]` in `SumacGame.int`).  
- Was **Low (1)**; Documents `LastAmBXQualityValue.ini` forced to **3 (High)**.  
- Launch cmd writes `3` into Documents Ambience on each start.  
- **In-game Options → amBX Quality → High may still be required** (`.biap` profile can override).

### Services

- `amBX Engine` / `amBX Service` often **Stopped** (need elevation to start).  
- Around game exit, many WER archives for **`Philips_amBX_USB`** (HAL crash loop) — separate from biahh; noisy, may confuse device presence.

---

## Crashes vs clean exit

| Time | What |
|------|------|
| **01:46:22** (pid 23004) | `Launch.log`: **`Closing by request`** — clean quit. FoS mission (sheep/chickens in log). |
| **01:35** | Older `biahh-v3607-2026.12.15-01.35.20.dmp` — prior session GPF, not the “played then stopped” report. |

Logs dir:  
`C:\Users\wolfi\Documents\My Games\BIA Hells Highway\SumacGame\Logs\`

---

## Key files

| Path | Role |
|------|------|
| `integrations/game_wrappers/ambx/ambx_com/ambx_com.cpp` | HH bootstrap, CreateFile A/W, Bink, sticky clear, menusbg schedule, Flat createEvent/Movie |
| `integrations/game_wrappers/ambx/ambx_com/build32/` | Win32 Release output `amBX_InterfacesCOM.dll` |
| `integrations/game_wrappers/ambx/Launch_biahh_openrgb.cmd` | PhysX beside exe, `.openrgb_new` swap, quality=3, Steam 15390 |
| `integrations/game_wrappers/ambx/player/ambx_hh.*` | HH scramble decode |
| `Documentation/ambx-surface.md` | Surface map (HH + RD3) |
| `Documentation/GAME_WRAPPERS.md` | Wrapper overview |

### Build / deploy

```text
cmake --build integrations/game_wrappers/ambx/ambx_com/build32 --config Release
```

On this machine cmake lives under VS 18 Insiders  
`…\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`

Copy DLL → `%LOCALAPPDATA%\OpenRGB\ambx\amBX_InterfacesCOM.dll`  
(or `.openrgb_new` if locked).

Env (Launch already sets):  
`OPENRGB_AMBX_COM=local`, `OPENRGB_GW_CAPTURE=full`, `OPENRGB_AMBX_HH_PLAY=1`, `OPENRGB_AMBX_BIAHH=<path to biahh.exe>`.

---

## Implemented behaviors (do not regress)

- Clear sticky exclusive cinematic before next movie/event (`hh.clear`).  
- After any non-logo cinematic (`loading`, `fos_intro`, midtro…), schedule **`menusbg`** ~3s later (`hh.ingame`) — wash fix only, not combat.  
- `.retr` / `.time` opens trigger matching `.ambx`.  
- `OPENRGB_AMBX_HH_PLAY=0` opts out of event-name sniff (default on; short names used to strobe).

---

## Do not re-litigate

- RD3 sticky `menu.ambx` — fixed (`rd3.clear_menu`).  
- HH scramble / PreloadMedia — working.  
- Top/Mid/Bot heights — unused in authored HH/RD3 packs.  
- Plugin Spatial rebuild — user-owned.

---

## Next steps (priority)

1. Confirm in-game **amBX Quality = High**; combat test; watch for `hh.play` / `hh.createEvent` / `hh.cf_probe`.  
2. If still silent: **why `PlayEvent` never opens files** — native / ProcessEvent hook on `PlayEvent` / `PlayEventAlways`, or quality/device early-out before CreateFile.  
   - `PlayEvent` is UTF-16 only in `biahh.exe`; `AmBXManager` also referenced from `SumacGame.u`.  
3. Once createEvent(data,size) starts firing, existing Flat handlers should light; verify Event.Play vtbl index.  
4. Optional: elevated start of `amBX Engine` / USB HAL; tame Philips USB WER spam.  
5. Later: Far Cry 2 (`D:\Steam\steamapps\common\Far Cry 2`, Dunia) — after HH combat.

### Verify

```powershell
Get-Process biahh
Get-ChildItem $env:TEMP\openrgb_gw_capture_biahh* | Sort LastWriteTime -Desc | Select -First 1
Select-String "$env:TEMP\openrgb_gw_capture_biahh.exe_<pid>.log" -Pattern "hh\.(play|movie|ingame|createEvent|cf_probe)"
Get-Content "$env:USERPROFILE\Documents\My Games\BIA Hells Highway\SumacGame\Logs\Launch.log" -Tail 20
```

---

## Related (same branch, not HH)

- **RD3 / ToCA:** JPAK + Bink/CreateFile + sticky menu clear + live `setCol` — largely working.  
- **FC2:** native Dunia templates / CamBXCOM; no Ambience folder — queued after HH.


## 15 Dec 2026 — live engine, speed, room radar

- **Live engine = no side-channel clears.** Once HH sends through EngineClient::Send, `hh.clear` on cinematics wiped
  the boot-time `BiAHH_RT_E` forever objects and the realtime colour stream (`BiAHH_RT_M`) went black after the
  first loading screen. With `g_engine_live` the side channel now only plays the Ubisoft / Gearbox / amBX logos
  (the game never sends those) and never clears; events and loading/cutscenes come from the game itself.
- **Speed.** Send → plugin was already 0–35 ms. The lag was HH's 0.25 s fades on a ~0.2 s colour stream.
  `AmbxPlayer::SetQuickFades(0.5, 0.06)` cuts fades under 0.5 s to 0.06 s. Now opt-in (`OPENRGB_AMBX_FAST=1`):
  the default runs the game's own fades, as Philips' engine does (1:1 parity). Render loop 30 → 60 fps.
- **Verified in game (run 19996):** death red-out (100 0 0 everywhere + fan + quake), hit flash, carbine flash
  (N only, ~0.15 s, by design) + shot/thud rumble, reload, orders, menus, loading. Explosions not yet exercised.
- **Room radar.** `GameWrapperCapture.cpp` `SampleAmbxRadar` replaces the blocky 3×3 floor grid; see the UI study.

## 16 Dec 2026 — HH replay vs Philips (engine route, recorded session)

- HH's own traffic was recorded with `record.on` and replayed through our DLL (`ambx_replay`, `ambx_compare.py`).
  Lights 87–98% within 0.03 of Philips, fans 94–100%, rumble 99%.
- Fixed on the way (see `integrations/game_wrappers/ambx/README.md`, "Matching Philips 1:1"): per-device fades,
  fade-out gives way, `<when>` locations add up, level per fragment, one movie per engine connection,
  hold (8/9) vs freeze (10/11), 60 fps render loop on a high-resolution timer.
- The HH movie path now goes through the engine (Send with p5 = 1) like any game; the old side channel
  (logo files, `hh.clear`) is off unless `OPENRGB_AMBX_HH_SIDE=1`.
