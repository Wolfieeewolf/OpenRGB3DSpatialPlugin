# Philips amBX wrapper

**Role:** thin interpreter. Games keep talking amBX; we send the cube to OpenRGB. The **plugin** (Game wrapper capture → **amBX wrapper** section) is where you set up mapping and check that the bridge is installed.

**Surface catalog (frozen):** [`Documentation/ambx-surface.md`](../../../Documentation/ambx-surface.md) — file/API map, wire contract, face ABIs, Known/Partial/Unknown. Prefer engine changes over thrashing face DLLs.

**Product rule:** no Philips USB hardware / Full Installer / windrvr6 required.

```
Game / amOEBA / FXGen  →  wrapper (shim | COM | soft/hooks)  →  SDK :6742 (pkt 12)  →  plugin map
```

## Happy path

1. Build Win32 Release pieces (below), once.
2. Elevated: `.\install_ambx_bridge.ps1 -Mode local` (COM + soft + **gw_session_watch** + amBXLink beside amOEBA/Defender + Test Tool shim)
3. In OpenRGB: add **Game wrapper capture**, open **amBX wrapper** → status should show COM / soft / session watch; place lights and pin under **amBX devices** (radar follows the seat).
4. Play an amBX title (or `ambx_play --udp` a library `.amBX_bn`). Compass lane lights when the feed is live.
   - **amOEBA:** Flash → `amBXLink.dll` (Zinc may extract it as `*fspext.dll`) → runtime/COM → GW01. Not screen-capture. Ensure `amBXLink.dll` sits beside `amOEBA.exe` or under `amBX\System`.
   - **COM titles:** Hell’s Highway / Far Cry 2 / Race Driver 3 (CamBXCOM `local`).
5. **SDK Test Tool:** run `%LOCALAPPDATA%\OpenRGB\ambx\Launch_amBX_TestTool.cmd` (shimmed + .NET 4 config + live-scrub patch). Stock Test Tool only pushed colours on the Play toggle; our mirror re-pushes while Play is on when you drag hue/sat/value **or change compass / Everywhere**. Play merges all three light tabs — clear Everywhere on each tab if only C should light. Program Files `TestTool.exe` still won’t feed OpenRGB.

Uninstall: `.\install_ambx_bridge.ps1 -Uninstall`.

| Client | What the wrapper does |
|--------|------------------------|
| API games / **SDK Test Tool** (`ambxrt.dll`) | Drop-in `ambxrt` shim next to the exe (bridge installers mirror Test Tool under `%LOCALAPPDATA%\OpenRGB\ambx\TestTool`) |
| HH / FC2 / RD3 / SDK COM | CamBXCOM → our `ambx_com` (`local`) |
| amOEBA / Defender | Zinc Flash → extension DLL → `FunctionTwo` markup → player → GW01. amOEBA unpacks `*fspext.dll`; Defender unpacks `0.mdd` (`ZrtamBXLink`, mangled exports). `ambx_com` hooks both in-process. |
| Illuminate | Soft desktop capture via `gw_session_watch` (`--desktop`) — no markup feed |
| WMP / Audio FXGen | Prefer `amBXEngineWMP` hook → scripts → GW01; without Philips, session watch soft `--meter` |
| Effect Editor / `.amBX_bn` | `ambx_play` or COM local |

### How a new amBX title attaches

| Load path | Drop-in / register | Face | Notes |
|-----------|-------------------|------|-------|
| `ambxrt.dll` beside exe | Copy our `ambxrt.dll` | `ambx_shim` | Philips-free |
| CamBXCOM CLSID | `install_ambx_bridge.ps1 -Mode local` | `ambx_com` | One elevated register |
| `amBXLink.dll` / `*fspext.dll` / `0.mdd` | Keep **stock** Philips beside exe; COM hooks in-proc | `ambx_com` | Do not replace TEMP `fspext` — Zinc unpacks stock; FunctionFour needs Philips `amBXLink` |
| Screen / desktop only | Watcher → `ambx_soft_capture` | soft | Illuminate |
| WMP visualization | Soft `--meter` **or** Audio FXGen WMP hook | soft / WMP | Soft needs no Philips |
| Shared engine | — | `AmbxEngine::Session` + `AmbxCube` / `AmbxMean` | Do **not** add a parallel emit stack |

Smoke: `.\smoke_ambx_parity.ps1`

### Engine route: OpenRGB as an amBX device (PCs with Philips amBX installed)

`ambx_device_client.exe` (target in `ambx_shim`, source `device_client/`) registers with the
stock Philips engine (`amBX_Service.exe`) as nine compass units (light + fan + rumbler each),
the way the SDK's Virtual amBX Test Tool does. Every amBX app that talks to the engine
(games, FXGen, Illuminate, DirectControl) then reaches OpenRGB with no per-game DLL. It
forwards to the plugin through `AmbxCube::EmitPlayerFrame`, the same path `ambx_play` uses.

```powershell
ambx_device_client.exe                     # run until Ctrl+C
ambx_device_client.exe --seconds 30 --log client.log --verbose
ambx_device_client.exe --no-openrgb        # log only
```

Tested with SDK `amBX_Example_1a` and Hell's Highway (its own `winmm.dll` renamed away): all
27 devices resolve by name, and light (`r g b` 0..100), fan (0..100) and rumbler
(`waveform intensity speed …`) commands arrive. HH sends `amBX_fade` with the time in the param
(`+00:00:00.25`); the client fades lights and fans over that time. Close
Virtual amBX with its window, not by killing it, or the engine may stop serving device drivers
until the amBX Service restarts. The per-game `winmm.dll` stays the route for PCs without Philips.

### Matching Philips 1:1 (record, replay, compare)

The `winmm.dll` route has to drive the devices exactly as Philips' engine would. To check a game:

1. With Philips amBX installed, create `%LOCALAPPDATA%\OpenRGB\ambx\record.on` and run
   `ambx_device_client --verbose` with its log saved. Our `winmm.dll` then leaves amBX to Philips and saves
   the game's traffic to the engine in `%LOCALAPPDATA%\OpenRGB\ambx\recordings\*.ambxrec`.
   Delete `record.on` afterwards.
2. `ambx_replay <file.ambxrec> --trace ours.trace` feeds the same calls, at the same pace, into our
   `amBX_InterfacesCOM.dll` and traces what it sends. `--script markup.xml` sends a test script instead, and
   `--dll <Philips amBX_InterfacesCOM.dll>` runs that through Philips' engine. `--then ms:other.xml`
   (repeatable) sends further scripts on the same connection, for tests that need more than one message.
3. `python replay/ambx_compare.py client.log ours.trace` compares each device: the match % and the time shift.
   `ambx_replay` prints `late:` for any call that returned well after its time, and how long the call itself
   took (a stall would skew the compare). It opens every connection the recording needs before it starts,
   as connecting to Philips' engine can take seconds.
4. `python replay/ambx_regress.py` replays every saved session at once and checks each device against the
   saved baseline: run it after any change to the player or engine. It checks the first 120 s by default
   (two minutes); `--full` runs whole sessions (as long as the longest one), `--only hh2,ovl` picks cases.
   `--add NAME rec.ambxrec client.log` saves a session as a case, and `--update` (twice, for a new case)
   folds the scores into the baseline. Cases stay outside the repository, in
   `%LOCALAPPDATA%\OpenRGB\ambx\regress\`, since recordings and engine logs hold game data. A device fails
   when it drops more than half a point below its baseline.

Results so far: Big Buck Bunny demo 100% on every device; Hell's Highway (4 min of play, loading screens,
cutscenes, gunfire) fans 99–100%, lights 99% on six of nine cells (nw/ne 95–96%, n 89%: menu ties and
click timing), rumble on/off 99%, no time shift. A second HH session (9 min): lights 97–99% (n 93%), fans
and rumble 100%. Overlord (29 min, menus, level loads, play): 100% on every light, fan and rumbler.
Operation Flashpoint demo (95 s): lights 96–97% (fast flickering fire is sensitive to 20 ms of timing), fans
and rumble 100%.

Philips' rules found this way, now in the player:

- **Who gets a cell.** Higher level/importance wins first. At equal rank the location decides: one or two
  compass names beat `everywhere` (and `anywhere`), which beats three or more names, and fewer names beat
  more. An object holding a cell keeps it against any later object of the same rank, however narrow,
  with one exception: an `everywhere` object takes cells held by an object that names three or more
  locations (but not two or fewer). Operation Flashpoint's white flashes rely on it.
  When a cell comes free, the same order picks among the objects still running. Between objects equal in
  all of these, the one from the older message wins. Within one message, and when a cell comes free from
  a higher level covering two equal objects, Philips' pick changes from run to run (it follows the heap:
  the same test script gave the older object on one cell and the newer on another, and swapped between
  runs), so no rule can match it; ours takes the later-declared object within a message and the older
  message otherwise, which is what Philips picks most often. HH's menu (two equal red objects on N under a
  menu click) is the main place this shows.
- **Exclusive.** A live exclusive fragment silences only the next level down that holds any fragment, even
  one whose objects have not started yet. HH's urgent hit flash stops the low-level live fans, unless a
  high-level reload is waiting to start, in which case the fans keep blowing.
- **Withdrawn media.** A retract can name several fragments at once (space-separated). Values of withdrawn
  media are not removed: each device keeps its value until its location is touched, that is until an
  object newly covers or leaves it. A `<when>` change that keeps the location covered is not a touch,
  unless it changes the object's states (Supreme Commander's menu movie: its 1 s fade `<when>` handing over
  to the 3 s one clears the game's withdrawn black everywhere; paused before that, Philips stays dark). New
  media of the same name replaces the old value at once. Touches count across the whole engine (scene and
  movies share them), except a frozen movie's (Supreme Commander's frozen score movie steps round the sides
  all game without clearing anything).
- **Level per fragment.** `<level>` and `<exclusive>` belong to the fragment they were sent with, not to the
  whole experience (HH sends every fragment in one experience, `BiAHH`, each with its own level).
- **Several `<when>`s.** Every `<when>` that currently holds adds its locations (they add up; they do not
  take turns). HH's loading screens rely on it.
- **Fades are per device.** A new fade starts from what the device shows now, whatever drove it before, and
  runs at full length (the game's own fade time; `OPENRGB_AMBX_FAST=1` shortens short fades, off by default).
  Falling back to a weaker object uses that object's fade time. A light whose object ends or is retracted,
  with nothing else on it, goes dark at once (TOCA 3's logo lights; fading it out scored lower everywhere).
- **Movies.** One movie per engine connection; a game may run two at once (HH: a loading screen on one
  connection while the next cutscene loads on another). Engine slots 8/9 *hold* a movie (its output stays),
  10/11 *freeze* it (its output goes dark); in both its clock keeps running. Its clock starts when the game
  began sending it: a long script takes a while to cross the mailslot (Supreme Commander's 33 KB intro, 65 ms),
  so `ambx_replay` moves a replayed movie's clock back to its first piece. Every seek is applied exactly,
  however small; a seek back replays objects that had ended in between (HH's intro: a 0.45 s step back turns
  an ended fan back on). Light fades run in real time (Philips hands them to the device), so a seek does not stretch
  or replay a fade.
- **Values.** Values above 100 are clipped to 100 on the devices.
- **Frame rate.** Philips updates the devices as soon as a message arrives. Ours wakes its render loop on
  every message, and otherwise runs at 60 fps on a high-resolution timer (a plain `sleep_for(16 ms)` gives
  ~32 fps on Windows, which loses HH's 40 ms gun flashes). Frames go to OpenRGB outside the engine lock, so a
  slow OpenRGB link never holds up the game's own call.
- **Released connections.** When a game releases an engine connection, Philips drops every experience and
  media that connection sent, at once. Overlord closes its connections between levels, and its loading-screen
  glow (60 s long) ends there, not when its own time runs out.
- **Own location plus whens.** An object that names a location keeps it while its `<when>`s add theirs (the
  amBX logo sting's sunburst stays on nw as it spreads to n, w and c). An object with no location of its own
  lights only where its whens say (HH's fire flashes light only N), and with no when holding it lights
  nothing at all (Operation Flashpoint has two such flashes).
- **End.** When the last object ends, the devices are switched off.

## Build (Win32 only)

```powershell
foreach ($p in 'ambx_shim','ambx_com','ambx_soft','ambx_bridge','ambx_hooks') {
  cmake -S tools/game_wrappers/ambx/$p -B tools/game_wrappers/ambx/$p/build32 -A Win32
  cmake --build tools/game_wrappers/ambx/$p/build32 --config Release
}
```

Outputs land under each `build32/bin/Release/`. The bridge installer copies them to `%LOCALAPPDATA%\OpenRGB\ambx\` and registers COM / watcher.

Per-piece scripts (`install_ambx_com.ps1`, `install_ambx_shim.ps1`) stay for debugging only.

## Wire (keep in sync with plugin)

- Lights: 3×3×3 cube → **9×3** Keyboard DeviceGrid (`frame_type=2`), source `amBX`.
- Fan / rumble: **AmbxAux** (`frame_type=3`, 1×9 RGB = fan / rumble / speed).
- Capture log: `%TEMP%\openrgb_gw_capture_*.log` (`OPENRGB_GW_CAPTURE=full|sampled|0`).

HH scramble: runtime keytable from the user’s `biahh.exe` (`OPENRGB_AMBX_BIAHH` or Steam probe) — never ship the table. `.amBX_bn`: XOR key `ambxsdk`; binary `type=2` trailers are not markup. OneShot Viewer `CHAPTER1.AMBX`: repeating XOR key `"amBX"` (`AmbxXor`); `ambx_com` auto-loads the `CONTENT\CHAPTER1.AMBX` resource on Connect/RegisterApp (no soft stand-in).

**Never commit** game files, key tables, SDK binaries, or Philips DLLs. Local `_scratch/` is gitignored.

Shared emit helpers (`gw_udp_emit` + `gw_sdk_client`): [`../common/`](../common/). Cube helpers: [`cube/`](cube/). Plugin overview: [`Documentation/GAME_WRAPPERS.md`](../../../Documentation/GAME_WRAPPERS.md).

## RE notes (maintainers)

| Finding | Detail |
|---------|--------|
| CamBXCOM | CLSID `{8C779023-…}`, IID `{2FEBF6A6-…}` — one choke point for COM clients |
| HH `.ambx` | Alphabet tab+`0x20..0x7D`; keystream 274 u32s in `biahh.exe` `.data` (hist. `0x1660CF8`) |
| amOEBA | Flash/Zinc → `amBXLink.dll` (`FunctionOne`…`Five`; unpack name `*fspext.dll`). Missing `amBXLink.dll` on PATH → AV in FunctionFour. Not a soft-capture title. Options **N/S/E/W** = **goal-colour wall** (`n ne nw` / `ne e se` / …), not room rotate. Stock Flash bakes `goallocation` into `startupscript`; `ambx_com` rewrites that `<location>` in place (LL mouse hook + `%LOCALAPPDATA%\OpenRGB\ambx\amoeba_goal` / `OPENRGB_AMBX_GOAL`). Default East. |
| Defender | Zinc unpacks `ZrtamBXLink` as `%TEMP%\wrd*\0.mdd` (mangled `?FunctionTwo@@YAHPAD@Z`). Flash `Setup` must return 0 — stock returns 1 on re-entry; `ambx_com` coerces + hooks FunctionTwo / SetLight / SetFan / SetRumble. Optional `OPENRGB_AMBX_PROBE=1` forces a 2s orange grid. |
| Heights | Zinc markup has no height tags — `EmitPlayerFrame` uses Every (all 3 bands), Philips “any”. Override with `OPENRGB_AMBX_MARKUP_HEIGHT=middle\|top\|bottom`. SDK `createLight(loc,height)` still differentiates Top/Mid/Bottom. |
| OneShot Viewer demos | ScriptLoader XOR @ `0x412850` with key `"amBX"`; resource type `CONTENT` / name `CHAPTER1.AMBX`. Gate “Could not start playback” @ `0x4091a0` — COM inject bypasses Viewer submit. |
| AmbxAux | `frame_type=3`: 9×(fan,rumble,speed) bytes, then 9×waveform id (`amBX_hit` / `thud` / `explosion` / …). |
