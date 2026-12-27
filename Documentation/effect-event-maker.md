# Effect / Event Maker (design)

Status: **production path** - Actions authoring + Triggers (Manual + Windows + Linux + macOS). Pack format version **5**, bindings format version **1**; other versions are refused.

Captures the agreed direction: plugin-wide user-authored Actions bound to event catalogs (games, OS, manual, later media).

## End goal

User-authored **Actions** (no coding) play through OpenRGB when something happens:

| Trigger source | Examples |
|----------------|----------|
| Games | Minecraft damage, low health, weather, biome, ... |
| OS | Lock/unlock, sleep/wake; Windows also focus/display/device/battery |
| Manual | Preview / test from the plugin UI |
| Media (later) | VLC / scripted Movie Syncs by timestamp |

Same packs everywhere. Only the **event catalog + bindings** change per source.

Inspired by amBX / Chroma-style "event -> look", but editable without an SDK. Not a full xLights/Vixen show suite.

## Why not author in xLights / Vixen

- Would force a **second layout** (devices already live in this plugin's 3D map).
- Keyboards/mice/etc. don't map cleanly as E1.31 fixtures.
- Wrong timescale (season shows vs short event clips).

Optional later: import **baked** channel data. Primary authoring stays in-plugin against the existing LED map.

## Plugin packaging

- **v1:** authoring + player + bindings live in **3D Spatial**.
- **Portable contract:** Actions files + playback rules so other OpenRGB plugins could play the same packs later.
- Do **not** rely on plugins calling each other live; share **files + a player**.

## Actions (current)

- Timeline length: short clips up to about **60 seconds**.
- Modes: one-shot, loop forever, or loop **while event active**.
- Targets: All (pack) -> **scene zone** (Object Creator -> Zone) -> device -> OpenRGB HW zone -> LED.
- Scene zone rows mirror `ZoneManager3D` groups (Desk / Wall / ...), each with **All LEDs** plus member controllers. Drag controllers in the gutter to reorder (drives **Sequence** space).
- Timeline marks appear **only on the row matching that target** (no ghosting onto child rows).
- Pack `devices` lists scene controllers in scope (empty = whole scene).
- Catalog categories: **Basic** | **Pixel** | **Volume** (toolbar and right-click share `ActionCatalog`).
- Adding effects: the **Effects** menu (by category) - click an effect, then click a row to place it (Shift+click places several, Esc cancels) - or drag it straight out of the menu onto a row. Right-click a row for Add effect. **Colours**, **Gradients** and **Curves** menus work the same way: drag onto the timeline or a clip, or click to apply to the selected clip; right-click an item for its own tools (change a quick-pick colour, replace / delete / reset a gradient preset).
- Authoring entry points: **Object Creator** -> Zone / Actions / **Triggers**.
- Triggers file: `{PluginRoot}/triggers/triggers.json` (format `openrgb3d.triggers` v1).
- Event sources shown only for this OS/build: **Manual** always; **Windows** / **Linux** / **macOS** OS catalogs on their platforms. Game/app bridges later.
- Spatial sampling:
  - **Play on** (`play_bounds`): `track_lights` (this row's LEDs) or `room_box` (full room). Media defaults to track lights.
  - **Travel** (`axis_space`): Device / Room / Sequence  -  coordinate frame for direction and wipes.
  - **Origin** (`origin_ref`): layout reference point name, or empty = room center.
  - Preset directions or custom yaw/pitch; Left/Right (+/-X), Down/Up (+/-Y), Forward/Back (+/-Z).
- Storage: `{PluginRoot}/triggers/effects/*.action.json` (Triggers) or `{PluginRoot}/movie-sync/effects/<category>/` (Movie Sync). Format `openrgb3d.action` v5.
- Libraries start **empty**  -  install looks from [OpenRGB3DSpatialPresets](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPresets), or author/Import in the Action Editor.

### Editing in the Action Editor

| Action | How |
|--------|-----|
| Undo / redo | Ctrl+Z / Ctrl+Y (or Ctrl+Shift+Z), or the arrows in the top bar. A short pause or the end of a drag closes a step. Unsaved changes show as `*` in the title; closing asks to save. |
| Play / stop | Space, or the play button: plays from the playhead. The menu next to it plays the whole pack from the start or only the selected track (Shift+Space). Home goes to the start. |
| Follow playhead | Toggle in the transport bar: the timeline turns the page as the playhead moves. |
| Zoom | Ctrl+wheel, the zoom slider, or **Fit** to show the whole pack. |
| Snapping | Clip edges stick to other clips, the playhead, markers and the pack ends; a dashed line shows the snap. Toggle with the magnet button, or hold Alt to place freely. The playhead snaps while scrubbing. |
| Markers | Press **M** to drop a marker at the playhead (tap along while playing to mark the beats or cues). **[** and **]** jump between markers. Right-click the ruler to add, rename, delete or clear markers. Right-click a clip for **Fit between markers**. Markers are saved in the pack (`markers`) and only help authoring - playback ignores them. |
| Save | Ctrl+S or **Save**. |
| Move and copy clips | Drag a clip to move it, its ends to resize it; Ctrl+drag leaves the original and moves a copy. Escape during a drag puts everything back. |
| Select clips | Click, Ctrl+click to add or remove one, drag over empty space for a box, Ctrl+A for all. Ctrl+C / X / V / D copy, cut, paste and duplicate; Delete removes. |

### Event edges

| Edge | Meaning | Pack loop notes |
|------|---------|-----------------|
| **Level** | `true` start / `false` end (lock, hold, display, battery, app focus) | `while_active` stops on `false` |
| **Pulse** | One-shot edge (device plug, logon, foreground_changed) | `while_active` is coerced to **Once** so playback ends |

### Clip types

| Category | Types |
|----------|--------|
| Basic | `solid`, `fade`, `pulse`, `wipe`, `chase`, `twinkle`, `alternating`, `strobe`, `spin`, `candle`, `dissolve`, `wave`, `blink`, `cycle`, `colorwash` |
| Pixel | `plasma`, `snow`, `fire`, `balls`, `bars`, `scanner` |
| Volume | `spherewipe`, `orbit`, `ripple`, `meteor`, `noise3d`, `burst`, `fill`, `comet`, `confetti`, `helix` |
| Movie | Real 3D effects round you: explosion, fire, lightning, rain, blizzard, tornado, underwater, big wave, aurora, fireflies, gunfire, laser bolts, fly-by, hyperspace, meteors, portal, police lights, searchlight, heartbeat, fog, ... |
| Media | `media_image`, `media_gif`, `media_text`  -  still/GIF/marquee mapped onto track UV (PixelScreen / xLights matrix style) |

**Tools** (Basic / Pixel / Volume / Media) are **not** bundled  -  they load from `action-editor/toolbox/` after you install the presets pack. Editor chrome only: solid colors, gradients, and intensity/period curves in `ActionCatalog`.

### Play space (Action-native, not stack Spatial Anchor)

Actions are for Movie Sync cues, triggers, and event packs. They do **not** use the effect-stack Spatial Anchor combo. Each clip carries:

| Control | Values | Meaning |
|---------|--------|---------|
| **Play on** (`play_bounds`) | `track_lights` (default on device rows / media) \| `room_box` | AABB used to normalize UV / world samples  -  keyboard marquee stays on the keyboard when track-local |
| **Travel** (`axis_space`) | `device` \| `room` \| `sequence` | Coordinate frame for direction / wipes |
| **Origin** (`origin_ref`) | Layout reference point **name**, or empty = room center | Cue centre  -  same viewport refs as the rest of the plugin |

Stack Spatial Anchor and Action `origin_ref` both read the **same layout reference list**. They do not overwrite each other: a Movie Sync layer on `me` does not rewrite an Action wash authored at room center.

**Named refs = surround calibration.** Prefer short role names that travel across rooms: `me`, `chair`, `lounge`, `screen`, `tv`, `monitor`, `front`, `rear`, `left`, `right`, `ceiling`, `floor`, `top left`, ... Place matching names on your grid; packs resolve by name. Opening a pack lists required refs and any missing ones. Map Controllers remains the escape hatch for Advanced device-name remaps.

**Content tiers (same movie, different ambition):** ship Basic / Intermediate / Advanced packs (folders/names only  -  no special engine). Basic ≈ room washes + simple L↔R; Intermediate ≈ more refs/zones; Advanced ≈ device tracks + layout share.

### Effects with a shader

`shader: <name>` in a tool's header binds a Volume-style body, `<name>.fs` beside it in the toolbox. The GPU works out `volumeMain` at the place of every light in the room; without the GPU the clip paints nothing. Such a tool has no script. Several tools can share one body with other slider starts (rain, snow and embers are each a swarm of particles).

| Header line | Meaning |
|-------------|---------|
| `slider: key 60 \| Label \| What it does` | A slider of its own, 0..100, under **This effect** in the editor. The body reads it as `set_key` (0..1) |
| `colors: 1230B0 3A7BFF ...` | The colours a new clip starts with |
| `seconds: 8` | How long a new clip is |
| `towards: right` | The direction a new clip starts with |
| `knobs: direction` | Shows the direction for a body that uses `clip_way` |

The body can use everything a Volume look can ([effects-engines.md](effects-engines.md)): `particleMain`, `particles:`, `vfx*`, `u_lights`. It writes light, place on the clip's colours and how white hot. `resources/shaders/effects/clip.glsl` adds what a clip knows:

| Name | Meaning |
|------|---------|
| `clip_progress`, `clip_seconds`, `clip_length` | Where the clip is: 0..1, seconds since its start, its length |
| `clip_way` | Its direction |
| `clip_low`, `clip_high` | The corners of the room in the clip's box |
| `clipNear(p01)` | 1 at the lights and walls, 0 in open air: light lands on things |
| `clipLight(r)`, `clipThick(wanted)` | One of the user's lights; a thickness that doesn't slip between them |
| `clipSwarm(p01, gain, room)`, `clipShow(light, place, hot)` | Light of a swarm of particles; the result to write |

Give each one **Near your lights** (`aim`) and **Room light** (`room`), so they work on a desk as well as in a whole room.

**Script VFX functions:** `.fx` scripts can call the VFX vocabulary that `.fs` bodies get from `resources/shaders/effects/vfx.glsl`. Each has the same maths on the CPU interpreter and the GPU translation, so a script looks the same either way:

| Function | Returns |
|----------|---------|
| `fbm(x, y, z, octaves)` | Fractal noise 0..1 (octaves 1–5, 0 = 3) |
| `ridge(x, y, z, octaves)` | Ridged noise 0..1: creases for lightning, cracks, veins |
| `glow(dist, soft)` | Hot core with a soft rim around `dist = 0` |
| `gauss(dist, soft)` | Plain soft falloff around `dist = 0` |
| `streak(dx, dy, dz, ux, uy, uz, along, side)` | Comet head with a tail trailing behind direction `u` |
| `smoothstep(a, b, x)`, `mix(a, b, t)`, `exp(x)`, `pow(x, y)`, `len(x, y, z)` | As in GLSL (`pow` clamps `x` at 0) |
| `beat(t, sharpness)` | Sharpened sine pulse 0..1 |
| `envelope(progress)` | Quick attack, late release 0..1 for `loop: once` looks |

Colour still comes from the clip's gradient (`paint`), so these shape the light and the user's palette stays in charge.

**Thumbs:** timeline thumbs of effects with a shader are drawn by the same GPU code as the lights, a few at a time, and kept.

**Clocks / progress:** once fades and envelopes use `ClipSpanProgress`; script `progress` uses `ClipSweepProgress`; forever / `while_active` ambient time uses `GpuAnimMs` / `GpuAnimMsOr` (continuous player elapsed — not wrapping `local_ms`).

**Smooth light:** no strobes. A flash rises in about a tenth of a second and fades out slower, and there are never more than three a second.

**Seamless play (once vs loop):**

- **`loop: once`**: drive the look with span/sweep `progress` (0→1; speed may finish early but must not wrap), fade to **black** before the end, then the player clears LEDs. No `fract` on progress. Helpers: `ClipSpanProgress` (envelope / once fade), `ClipSweepProgress` (script `progress`).
- **`loop: forever` / `while_active`**: animate from continuous `u_time` / script `time_ms` only (`GpuAnimMs` / `GpuAnimMsOr`), never wrapping `progress` or `local_ms`, which flashes at the pack seam.
- Every path that empties the player (Stop, uncheck, level-off, natural end, Movie Sync / Triggers stop) calls `ClearActionPreview`.

**Placement (world scripts and shaders):** clip `origin_ref` (layout reference point name, or empty = room center), `origin_offset_x/y/z` (% of half-room), and `effect_size` (0.05–2.0). Scripts can read `ox` / `oy` / `oz` / `effect_size`. Sample normalize uses `play_bounds` (track LED AABB vs full room box).

## Pack file schema (v5)

Extension: `.action.json` (JSON, UTF-8). `version` must be `5`. A clip without `play_bounds` gets its row's default (table below).

Hand-authored packs: pack identity -> playback -> tracks -> clip type / timing / brightness / colour / motion. `//` and `/* */` comments are accepted on load; saving from the in-app editor drops comments but keeps this field order. Templates and stock looks live in the [presets repo](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPresets). Folder map: [content-library.md](content-library.md).

```json
{
  "format": "openrgb3d.action",
  "version": 5,
  "id": "desk_ripple",
  "name": "Desk ripple",
  "duration_ms": 5000,
  "loop": "once",
  "priority": 10,
  "devices": ["Keyboard", "Mouse"],
  "tracks": [
    {
      "name": "Desk",
      "target": { "kind": "scene_zone", "scene_zone_name": "Desk" },
      "clips": [
        {
          "effect": "ripple",
          "start_ms": 0,
          "end_ms": 2500,
          "direction": "right",
          "axis_space": "room",
          "play_bounds": "room_box",
          "origin_ref": "me",
          "axis_mode": "preset",
          "speed": 1.0,
          "intensity": 1.0,
          "gradient": [
            { "pos": 0.0, "color": "#00AAFF" },
            { "pos": 1.0, "color": "#FFFFFF" }
          ]
        }
      ]
    },
    {
      "name": "Desk All LEDs",
      "target": {
        "kind": "scene_zone",
        "scene_zone_name": "Desk",
        "flatten_leds": true
      },
      "clips": []
    }
  ]
}
```

### Fields

| Field | Notes |
| ----- | ----- |
| `loop` | `once` \| `forever` \| `while_active` |
| `duration_ms` | 1...60000 |
| `priority` | Higher wins when multiple packs want the same LEDs |
| `devices` | Optional scene controller names; empty = all |
| `markers` | Optional `[{ "ms", "label" }]` timing markers for authoring (sorted; playback ignores them) |
| `target.kind` | `all` \| `device` \| `zone` (OpenRGB HW zone) \| `leds` \| `scene_zone` (a zone of the plugin's own, `ZoneManager3D`) |
| `target.scene_zone_name` | Required for `scene_zone` |
| `target.flatten_leds` | Optional; synthetic All LEDs row under a scene zone |
| `clips[].effect` | See table above |
| `settings` | Optional: the effect's own sliders, `{ "key": 0...100 }`. One left out keeps its start |
| `axis_space` | `device` \| `room` \| `sequence`  -  travel frame; default Room on All/scene_zone, else Device |
| `play_bounds` | `track_lights` \| `room_box`  -  UV/world canvas; default by row, see below |
| `origin_ref` | Layout reference point name; empty -> the row's default centre (below) |
| `axis_mode` | `preset` \| `custom` |
| `axis_yaw_deg` / `axis_pitch_deg` | Custom unit axis in the chosen travel frame |
| `intensity_curve` | Optional `{pos,value}` envelope over **clip length** (0...1) |
| `period_curve` | Optional `{pos,value}` waveform over each **period_ms** cycle (0...1); multiplies with envelope |
| `period_ms` / `speed` | Cycle length and rate; `period_progress` available to `.fx` scripts |
| `min_intensity` / `max_intensity` | Script floor/ceiling (always editable in Brightness) |
| `blend` | Optional: `normal` (default) \| `add` \| `screen` \| `lighten` \| `multiply` \| `darken`. How the clip combines with tracks listed above it. `add`/`screen` let flashes and hits brighten a background instead of covering it; `add` eases into full brightness instead of clipping flat |
| `trail_ms` | Optional 0...10000 afterglow: lights the clip touched fade out over this time in real time (squared falloff, brightest wins) |
| `layer` | Optional lane inside the track (default 0). Lanes paint in order, each over the ones before it, using each clip's `blend`; `normal` plays the effect as-is |
| `motion` | Optional keyframes, sorted by `at` (fraction of the clip, 0...1): `{ "at", "offset_x", "offset_y", "offset_z", "size", "yaw_deg", "pitch_deg" }` (same units as the clip's own fields, at most 64). Between keys the clip glides (smoothstep); before the first and after the last it holds. When present they replace the clip's static offsets, size and yaw / pitch during playback |
| `motion_linear` | Optional: constant-speed moves between keys instead of easing |
| `media_path` | Image/GIF file for `media_image` / `media_gif` |
| `media_text` | Marquee string for `media_text` |
| `media_scroll` | Scroll media across Device/Room UV (direction + speed + period) |

**One centre per clip.** The row decides the default and a picked `origin_ref` always wins:

| Row | `play_bounds` for new clips | Default centre | Offsets / size are a % of |
| --- | --- | --- | --- |
| All (this pack) | `room_box` | Room anchor | The room |
| Scene zone | `track_lights` | Middle of the zone's lights | The zone |
| Device / zone / LEDs | `track_lights` | Middle of the row's lights (Device frame: the device's own frame) | The row's lights |

A scene zone is its own little room: a pulse on a "PC case" zone grows from the middle of the case across every controller in it. The Placement section shows the clip's centre in words.

**Motion in the editor.** The Motion section records a key at the playhead from the current Offset, Size, Yaw and Pitch. Once a clip has keys, those fields show the moving values at the playhead and changing one sets a key there (auto-key, like a video editor); keys can also be edited in the table, and show as diamonds along the clip that you can drag to retime (the clip's thumbnail follows the motion).

Tracks may also carry `layers` (an array of `{ "name", "muted" }`, one per lane, written only when a lane is named or muted, or the track has more than one) `layers_open` (show every lane at full height) and `lane_height` (pixels per open lane, when changed). Solo is an editor audition and never saved.

**Device view.** Device, hardware-zone and scene-zone rows have an eye button in the gutter. It opens a small window (one per row; it can sit on another screen) showing only that row's lights in their live preview colours. **Flat** is 2D and uses OpenRGB's own layout: matrix zones show as their key grid with key names, strips and single LEDs as rows of cells (long strips wrap), one block per zone; custom controllers use their own X/Y grid. Hover a cell for its name and colour. **3D** is the plugin's GPU viewport with a private copy of just this controller or zone on a small grid, like the Custom Controller preview: right-drag to orbit, left-drag to pan, wheel to zoom, **Frame** to re-aim. Both follow editor previews, triggers and Movie Sync alike.

**Layer lanes in the editor.** Any number of effects can play on one row at once, each in its own lane, like effect layers in xLights or Vixen. An effect dropped, pasted, moved (one or a whole selection) or stretched over another one on its lane goes onto a new lane on top, so every stacked effect keeps a lane of its own and nothing hides behind anything else; the row opens to show its lanes when that happens. With the lanes open you can aim a drop at a lane, and it stays there when nothing else plays on that lane then. Folded, a row with up to three lanes shows them as thin stripes; with more, its effects draw full height with the top lane in front and a "+N" badge on each effect that others overlap, plus a "N layers" button; unfolded, the row grows to one lane per layer, with a name and **M** (mute) / **S** (solo) buttons in the gutter. Drag the bottom edge of an open row in the gutter to make its lanes taller or shorter. The row menu adds a layer, folds or shows the lanes, renames a layer, and removes empty layers.

**Playback.** Previews and runtimes tick at about 60 fps. Each controller is flushed as often as it keeps up with (at most every 12 ms), so a slow device does not hold back the rest. When several trigger or Movie Sync cues play at once they share one frame: they blend in priority order (each clip's `blend` applies across cues too) instead of the later cue blanking the earlier one, and controllers are flushed once per frame.

**Room FX.** The top row of the timeline, **Room FX (over everything)**, holds effects that play over the whole show after every other row has painted, using each clip's `blend`: a solid colour on `multiply` grades or dims everything, an `add` flash punches over the lot, a slow `darken` pulls the room down for a moment. It has its own layer lanes like any row. In a pack file it is a track whose target is `{ "kind": "all", "room_fx": true }`.

**Colour mixing.** Stacked layers, tracks and cues blend in linear light at full float precision, the way real light adds, and only the finished mix is turned into the 8-bit colour sent to the device. Dim fades stay smooth however many layers sit on a light, `add` of two half-bright lights gives a natural brighter light instead of clipping to full, and GPU field effects keep their fine levels until the final write.

**Grid overlay.** With the room grid overlay on, **Effect field** shows every room-space clip that is playing (field effects, 3D shaders and effect scripts alike) sampled through the room with the same mapping the LEDs use, stacked in lane and track order with each clip's own `blend`, exactly as the lights mix them; any number of layers show. Device-space and sequence clips have no room-wide shape, so they only show in **Real light**, which lights the room from what every LED is actually showing.

## Triggers (v1)

```json
{
  "format": "openrgb3d.triggers",
  "version": 1,
  "bindings": [
    {
      "id": "bind_...",
      "enabled": true,
      "source": "manual",
      "event": "fire",
      "pack_id": "desk_ripple"
    }
  ]
}
```

| Source | Events | Platform |
|--------|--------|----------|
| `manual` | `fire`, `hold` | All |
| `windows` | See table below | Windows only |
| `linux` | lock/unlock, sleep/resume | Linux (systemd-logind) |
| `macos` | lock/unlock, sleep/resume | macOS |

### Windows events (Sound control-panel aligned)

| Event id | UI label (~ Windows Sounds) | Edge | How detected |
|----------|----------------------------|------|--------------|
| `session_lock` / `session_unlock` | Windows Lock / Unlock | Level | WTS session |
| `session_logon` / `session_logoff` | Windows Logon / Logoff | Pulse | WTS session |
| `device_connect` / `device_disconnect` / `device_fail` | Device Connect / Disconnect / Failed | Pulse | USB/HID `WM_DEVICECHANGE` |
| `battery_low` / `battery_critical` | Low / Critical Battery Alarm | Level | battery % (<=10% / <=5%; clears on recover) |
| `display_off` / `display_on` | Display off / on | Level | console display power |
| `remote_connect` / `remote_disconnect` | Remote desktop | Level | WTS remote |
| `foreground_changed` | Foreground window changed | Pulse | WinEvent hook |
| `app_activated` / `app_deactivated` | OpenRGB foreground | Level | process focus |

**Not available (yet / ever without hooks):** classic MessageBeep sounds  -  Asterisk, Critical Stop, Exclamation, Question, Default Beep. Those are played by apps via `MessageBeep`/`PlaySound` with no system-wide listener API short of injecting into every process. Toast / Action Center notifications need WinRT `UserNotificationListener` + user consent (deferred).

### Linux events (logind)

| Event id | UI label | Edge | How detected |
|----------|----------|------|--------------|
| `session_lock` / `session_unlock` | Session lock / unlock | Level | `org.freedesktop.login1.Session` `LockedHint` |
| `prepare_for_sleep` / `resume` | About to sleep / resumed | Level | logind `PrepareForSleep` |

Requires Qt DBus + systemd-logind on the system bus. No-op if logind is unavailable.

### macOS events

| Event id | UI label | Edge | How detected |
|----------|----------|------|--------------|
| `session_lock` / `session_unlock` | Screen lock / unlock | Level | `com.apple.screenIsLocked` / `Unlocked` |
| `prepare_for_sleep` / `resume` | About to sleep / resumed | Level | IOKit system power |

UI: Object Creator -> Triggers. Prefer **Once** packs for edge events (`device_connect`, `foreground_changed`, logon, ...).

## Runtime spine

```text
Event catalog (Manual / Windows / Linux / macOS  -  later games + apps)
        -> triggers/triggers.json
Actions (.action.json)
        v TriggerRuntime + pack player (priority order)
LED frames over time -> OpenRGB + 3D viewport (layout-aware)
```

## Later

Minecraft bindings, media cues, WinRT toasts, Discord.

## Non-goals for v1

- Endless timeline / full Christmas-show sequencing.
- Pixel-perfect multi-minute movie editors.
- Live E1.31 bridge as the main workflow.
- Cross-plugin in-process API.

## Code home

- `engines/actions/Action.*`  -  types, playback map, track color
- `engines/actions/ActionSerialize.cpp`  -  load/save JSON (`openrgb3d.action`, `.action.json`)
- `engines/actions/ActionPlays.*`  -  the packs that are playing (triggers, Movie Sync)
- `engines/actions/ActionApplier*.cpp`, `ActionClipBatch.cpp`  -  clips to light colours
- `engines/actions/ActionScript.*`  -  `.fx` scripts
- `engines/actions/ActionLibrary.*`  -  scan `triggers/effects/` (no bundled seed content)
- `ui/actions/ActionCatalog.h`  -  Action Editor Tools (`action-editor/toolbox/`)
- `ui/actions/ActionsPanel.*`  -  Object Creator -> Actions
- `ui/actions/TriggersPanel.*`  -  Object Creator -> Triggers
- `engines/triggers/*`  -  `triggers.json`, sources, TriggerRuntime
- `ui/actions/ActionEditorDialog.*`  -  Action Editor
- `engines/movie-sync/*`  -  Movie Sync player + catalog
- `ui/shell/PluginSettingsPaths.h`  -  feature folders under plugin data root (AppData `effects/volume|audio|media/`, …)
