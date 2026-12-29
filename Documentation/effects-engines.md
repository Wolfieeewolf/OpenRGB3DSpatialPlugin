# Effects engines

The player ships a **small set of engines** (power only). Authors drop **content** from the [presets repo](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPresets) under the feature’s own folder — like tracks for a player. Do not add a new engine per look, and do not bundle stock looks in the plugin.

**Folder name = feature / library category.** Full map: [content-library.md](content-library.md).

| Engine | Content lives in | Who extends it |
|--------|------------------|----------------|
| **Volume** | `effects/volume/*.fs` | Authors — thin `.fs` |
| **Audio** | `effects/audio/*.fs` | Authors — thin `.fs` on one FFT service |
| **Media** | `effects/media/*.fs` | Authors — image/GIF/texture `.fs` (not sound/movies) |
| **Shader Field** | `effects/shader-field/*.fs` | Authors — thin `.fs` |
| **Patterns** | `effects/patterns/*.kernel` | Authors — pattern kernels |
| **Triggers / Actions** | `triggers/effects/*.action.json` | Action Editor → Save for Triggers |
| **Action Editor Tools** | `action-editor/toolbox/` | Authors — `.fx` tools: a script, or `shader:` with a `.fs` beside it that runs `volumeMain` at each LED on the GPU, with sliders of its own ([effect-event-maker.md](effect-event-maker.md)). Media samples the full prepared frame at LED UVs. |
| **Reactive** | `effects/reactive/*.fs` | Authors — thin `.fs` that show key, mouse and gamepad presses |
| **Ambilight** | Player codec (no Effect Library folder) | Screen Mirror capture |
| **Movie Sync** | Player codec + `movie-sync/effects/`, `movie-sync/streams/` | Script API, VLC sidecars, browser extension (streaming), system media controls |
| **Game** | Player codec (`integrations/minecraft/` mod sources) | Minecraft bridge |

Shared hard services (FFT, HID input, screen capture, game telemetry) stay in the player. Engines stay **in the plugin binary** for now.

### Registration (plugin Load)

`RegisterPlayerEngines()` (`shared/PlayerEngines.cpp`) registers every engine: Screen Mirror (Ambilight), Movie Sync, the Shader Field files, the Volume / Audio / Media / Reactive files, Minecraft and the Game wrappers.

**Movie Sync:** add the effect to the stack and enable Script API. For VLC, cue timelines are **sidecars next to the video** (`Movie.movie_sync.json`); for streaming services they go in `movie-sync/streams/` and the browser extension ([integrations/browser-extension/](../integrations/browser-extension/)) reports what plays and where. The VLC scripts reach the plugin through OpenRGB's SDK server (start it in OpenRGB's **SDK Server** tab) and say in VLC's messages when it, the plugin or Movie Sync isn't there. Shared looks / VLC helper / authoring notes ship in the [presets repo](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPresets) under `movie-sync/`.

**Content pack:** the plugin does **not** ship Volume/Audio/Media looks, Action toolbox `.fx`, trigger actions, or Movie Sync catalogs. Install from [OpenRGB3DSpatialPresets](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPresets) into AppData (same folder names). Reload OpenRGB so disk registrations pick up new files.

---

## Shared author rules

1. Pick an engine first. If none fits, that is a new **programmed** effect — not a fake Volume file.
2. One effect → one primary content file (plus kernels/assets it references).
3. No parallel CPU formula beside a GPU `volumeMain` / field program for the same look (fail closed without the GPU).
4. Prefer shared globals (`speed`, `brightness`, `size`, `scale`, ...) over one-off knobs when >=2 effects need the same control.
5. Reject ports that need `iChannel`, `iMouse`, raymarch, webcam, or per-effect native hooks unless you are writing a programmed addon.
6. **GPU standard:** every effect's light colours, the pattern kernels, the Emitter + relay receivers, the 3D view and its room-grid overlay all run on Qt's QRhi (Direct3D 11, Metal or Vulkan). The engine adds the `#version` line and the uniforms. Author `.fs` bodies stay **versionless** and must use Core GLSL (`texture()`, no `texture2D` / `attribute` / `varying` / `gl_FragColor`). Avoid GLSL reserved identifiers (`layout`, `packed`, `flat`, `shared`, `half`, `fixed`, `filter`, ...); the presets smoke test checks them.

7. **Time and sliders:** `u_time` is **Speed-scaled seconds** in every engine (Shadertoy `iTime`; real seconds at Speed 100, frozen at Speed 0). Speed drives motion, Frequency drives hue cycling, **Size** is feature size, **Scale** is occupancy. Full slider and coordinate contract: wiki [Effect Controls](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/wiki/Effect-Controls) and [Coordinate Spaces](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/wiki/Coordinate-Spaces).
8. **One layer for both:** an engine fills one layer, and the lights and the room grid draw it with the same shader (`resources/shaders/layers/`). No second formula for either.

Porting helpers: [shader-conversion.md](shader-conversion.md).

### Shared control captions (glossary)

Same job → same wording across engines. Look-specific knobs stay look-specific.

| Job | Caption | Used by |
|-----|---------|---------|
| Map a 2D look onto the occupancy box | **Projection:** | Shader Field |
| Lay any 3D look out differently in its box | **Layout:** | Volume and Audio without a Layout of their own (`shared/RoomLayout.h`, `roomLayoutAt` in `effects/volume.glsl`) |
| Which way a moving pattern runs | **Runs:** | Moving pattern (strip kernels) |
| Which shell LEDs may light | **Parts of the room** | Volume `global: surface` |
| Which axis motion/fill travels | **Path:** | Volume/Audio `global: path` |
| Distance falloff from emitters/planes | **Reach:** | Screen Mirror |
| Wipe / action travel | **Direction:** | Actions, some Volume combos |
| Which face a look aims at | **Aim:** | Rotating cone (not the Parts of the room mask) |

Do **not** call Layout / Parts of the room / Path / Reach “Projection”. Form captions use a trailing colon; sentence case unless a proper noun.

---

## Volume engine

**Runs:** soft 3D fields via `shared/gpu/GpuField` hosted by `engines/folder-volume` (FolderVolume). LEDs use **true** `volumeMain` at their own spot; the finish (surface/hex/rainbow/…, `resources/shaders/layers/finish.glsl`), height bands and patterns follow in the layer shader (`layers/volume.frag`), one copy for LEDs and room grid. The room grid gets the field as an atlas of cells. Fail closed without the GPU.

**Colours:** Use **Effect's own | My colours | Rainbow** × Style **Flat | Rich**. Flat is one even colour wherever there is light, with a soft edge; Rich fades like light and adds shade, highlights and spectral rainbow. Default is Effect's own + Rich. Hue and Saturation tint both, rainbow too; Back to the effect's own restores authored `colors:`. Pack gloss in `out_color.b` for Rich tips (Flat ignores `.b`).

**Library category / AppData content:** Volume (`effects/volume/*.fs` — presets repo / plugin data root, not the C++ tree).

### Required header (FolderVolume)

```text
category: Volume
```

(`category:` in the file is optional for library grouping — registration uses the folder. Prefer `category: Volume` in new files.)

| Header keys | Meaning |
|-------------|---------|
| `global: media` | A picture or GIF the user picks, in `u_media` (an example until then). A `picture_sharp` slider says how fine it is, a `gif_speed` slider how fast a GIF plays; the body does the rest |
| `finish: light` | `out_color` = how much light, its place on the colours, how white hot: fades to black the way light does, no lift or gloss. For looks that light the room |
| `speed:` | What Speed starts at (0 when left out) |
| `particles:` | Thousands of glowing particles (up to 16384) drawn into the room, see below |
| `instances:` | When >0, forces the effect instance count (e.g. searchlight cone default) |
| `sample: room` | Wall/floor/ceiling UV (`RoomPlace`); default is origin-local occupancy |

Body: `void volumeMain(out vec4 out_color, in vec3 p01)`. `p01` is origin-local UV (anchor at 0.5) unless `sample: room`. `u_params[0]` = progress (Speed-scaled cycles); `u_time` = Speed-scaled seconds.

**Things that move (`particleMain`):** a look with bubbles, balls, sparks or stars works each one out **once a frame**, not again for every LED. Add `void particleMain(int i, out vec4 a, out vec4 b, out vec4 c, out vec4 d)` (up to 64 of them, or thousands with `particles:`; the numbers are yours: place, colour, size, ...) and read them back in `volumeMain` with `particle(i, 0)` to `particle(i, 3)`. Skip the ones too far away first, write the loop as `KEEP_LOOP for(...)`, and gather them with `vfxAddLight` / `vfxLightHue` so colours glide where two meet. Example: `effects/volume/bouncing-ball.fs`.

**Thousands of glowing particles (`particles: 6144`):** for fire, sparks, dust and stars. `particleMain` then says for each one: `a` = place in the box (0..1) and radius, `b` = how much light, its place on the colours, how white hot, `c` = where its tail ends (0..1) and 1 when it has one. The engine draws them all into a volume and works out how their light spreads. `volumeMain` reads both at its own place, at a small fixed cost however many there are:

- `particlesAt(p01)`: the particles right here,
- `particlesLight(p01)`: the light that arrives here from all of them, so far walls glow too.

Both give light, place on the colours, how white hot, ready for `finish: light`. `p01 * u_shape.xyz` measures the same in every direction (radii and light use it). Nothing is remembered between frames: give each particle its own clock from `u_time` and follow it from its birth in a few steps; `vfxCurl3` is the swirling air for that.

**Where the lights are:** Volume, Audio, Media and Shader Field layers tune themselves to the setup (**Effect fills: Automatic**), so a look suits a desk as well as a whole room without knowing about it:

- they fill a box round the lights they are for; its middle is the Spatial Anchor while that is on Automatic, any other anchor moves it,
- each light is as bright as the space half way to its neighbours (`ControllerTransform::light_gap`), in the colour of its own place, so small things don't slip between lights far apart; a device with one light stands for a tenth of the box,
- with few lights along the box (`GridContext3D::light_fineness`) Detail is lowered and Size raised. The sliders stay where the user put them.

A box the user drew stays as it is. For looks that aim at lights, a Volume body can also read:

- `u_light_count`, `u_lights[i].xyz`: up to 32 places (0..1 in the box) spread evenly over the lights; the count is 0 when none are known, so always have an answer for that,
- `vfxLightPlace(r)`: one of them, picked with r = 0..1,
- `vfxRun(layout, p01, turns, hue)`: which way a plain pattern runs through the room, for a **Layout** choice (round the walls, floor to ceiling, ...); it closes without a seam,
- `vfxLightsNear(p01)`: 1 at the lights, 0 away from them. Light that lands on things belongs there and on the walls, not in the air,
- `u_lights_low.xyz`, `u_lights_high.xyz`: the box to fill (round the lights, or the whole room when the user picks that under **Effect fills**), and `u_light_gap`, the usual gap between places (measured like `u_shape`): make nothing much thinner than that, or it slips between them.

**Spatial Anchor:** Volume (incl. Neon Grid), Audio, and Media follow the stack Spatial Anchor every LED frame. Origin-local UV recentres on the hub (`VolumePlace`). `sample: room` (Surface Ambient) keeps room-shell UV for the look; Scale / occupancy still gate it around the same hub. At **Scale 100%**, half-extents reach the farthest room face, so changing the hub recentres UV (0.5) but the lit box still fills the room — use Scale &lt; 100% or Position offset to see a tight translate.

**Shared VFX lib (`resources/shaders/effects/vfx.glsl`):** injected ahead of every Volume / Action / strip / Shader Field body. Opt-in `vfx*` helpers — SDF primitives (sphere/box/torus/capsule/plane/octahedron/hex), smooth min/max, rotations, domain warp, ridge/fbm, curl, streak, pulse/once envelopes, heat/palette colours, `vfxCoreRim` / `vfxShell`, `vfxDetailWidth` (Detail 0..1 → calm soft → hologram sharp). Prefer core+rim over a single fat blob for showcase looks. A `.fs` does not have to use any of it.

**Volume overlay atlas:** `kMaxResolution` = 64 (LEDs still point-eval). Default assist resolution 32. Set `resolution:` in the `.fs` header up to 64 for denser room-grid preview.

## Shader Field engine

**Runs:** 2D `spatialMain` via `shared/gpu/GpuField`. LED colours run `spatialMain` at each light's own UV, same idea as Volume; the projection (floor/walls/sphere/…) is in `layers/frame.frag`, for lights and room grid alike. The room grid gets the whole 1024×576 picture, top row first. Bodies load through `SpatialShaderCatalog::LoadShaderBodyFromPath` (same `#` / `key: value` header strip as Volume `.fs`).  
**Library category:** Shader Field (`effects/shader-field/`).

**Spatial Anchor:** same origin-local path as Volume (`VolumePlace` + `FillOverlayVolumeFrame`). Stack Spatial Anchor and Position offset apply every LED frame. Scale 100% behaviour matches Volume (hub recentres UV; occupancy still fills the room).

**Room-fill UV (authoring):** LED / overlay sample a **square** occupancy UV `[0,1]²` (not the 16:9 overlay atlas). Prefer Volume-style centred coords — **no** `u_resolution.x/y` aspect stretch:

```glsl
vec2 p = (uv - 0.5) * (2.0 * zoom);  /* edge mid |p|=1, corner √2 */
```

Do not hard-clip or soft-kill the field before `r ≈ √2` (that leaves a centre disc on the floor). Soft edge fades, if any, start past the UV corners. Wash/crest owns contrast — not a centred disc mask. Radial floor projection normalizes radius by √2 so box corners stay lit.

**Projection modes (UI order):** Floor / Ceiling (X–Z), Front / Back wall (X–Y), Left / Right wall (Z–Y), Sphere, Cylinder (Y), Radial floor, Box unwrap. Saved `projection_mode` uses stable enum ids (not combo index).

| Header keys (common) | Meaning |
|----------------------|---------|
| `class:` / `name:` / `description:` | Registration id + UI |
| `category:` | Library grouping (optional; folder wins) |

Author body: versionless GLSL with `spatialMain(out, frag_coord)`; uniforms `u_time` (Speed-scaled seconds), `u_resolution`, `u_params[0..3]` (zoom / contrast / hue / detail). `param:` lines beyond the first four feed `u_params[4..7]`; a matching `slider: name min max default [pct] | Label | tooltip` line shows it as an on-screen slider saved with the effect. Do not put `#version` in the file.

**Settings that only some modes use** (Volume/Audio/Media): name the chooser (the pattern's key or a `combo:`) and its entries, counted from 0, and the setting shows only while one of them is picked. On a slider the word goes before the first `|`, on a combo after its start value, on a global right behind its name: `slider: twinkle 0 100 40 pct @mode:0,3 | Twinkle:`, `combo: front_shape 0 @mode:9 | Front shape: | tooltip`, `global: path@mode:0,1`.

## Patterns engine

**Runs:** one `effects/patterns/*.kernel` at every light, at full size in the room (`kernelAt` in [kernel.glsl](../resources/shaders/effects/kernel.glsl)). Two places use it: the **Patterns** effect in Volume, and **Pattern** under Colours and patterns, where the kernel colours any other effect. A look with `pattern_source: kernels` gets the list of kernels as its modes, and the chosen one in front of its body. Only the chosen kernel is compiled. Header: `name:`, `index:` (its place in the list) and `colors:` (its own colours, dark to bright).

## Media engine

**Runs:** Volume host (`engines/folder-volume`) + media texture (`u_media`) + browse/GIF host.  
**Library category / AppData content:** Media (`effects/media/*.fs`). Images/GIF/textures only — not audio, not Movie Sync.

## Audio engine

**Runs:** `engines/audio/AudioMixer` splits what plays into six channels (kick, snare, hi-hats, bass, vocals, melody), each with a level and its hits. `AudioInputManager` captures the sound and applies the faders of the mixer panel. Volume fields use it via `engines/folder-volume` (`global: audio`, `finish: audio` or `finish: light`); **Listen to** picks the channel. It listens while a look with `global: audio` runs (`AudioInputManager::Listen`).  
**Follow music** (`engines/audio/FollowMusic`): any effect with `can_follow_music` in its `EffectInfo3D` has the Music card. The music speeds up the effect's own clock (`FrameTime`) and dims its light (`OutputGain`), so a look needs nothing for it.  
**Each channel by itself:** `param: audio_part kick` (or `snare`, `hats`, `bass`, `vocals`, `melody`) is how loud it is, 0..1; `audio_fill` is the one under **Listen to**. `audio_note 0` to `audio_note 11` is how much of each note of the scale sounds. `audio_build` rises while the bass is away, and `audio_drop` jumps up when it comes back. `audio_beat_run` counts the hits and glides from one to the next; `audio_tboost` is a clock that runs faster when it is loud.  
**Looks that go by pitch** (`audio_media: spectrum`): `u_media` is 64 pitches wide, low to high, and 73 rows high. The top row is now: red how loud, green a cap that falls slowly. The rows below are how loud it was, newest first; Speed says how fast they roll on, and `param: audio_roll` (0..1) is how far the next row has come, so a look can glide between them. Example: `effects/audio/audio-equalizer.fs`.  
**Looks that go by hits** (`audio_preset: beat`, `low_punch` or `notes`): after the look's own `param:` lines come the five newest hits, newest first: age and strength of each (age below 0: none), then the number of each, then the note that sounded (0..1 round the scale).  
**Library category / AppData content:** Audio (`effects/audio/*.fs`).

## Reactive engine

**Runs:** Volume host (`engines/folder-volume`) + the presses (`global: presses`). A look draws them any way it likes; the plugin only says where each one was and when.  
**What a look gets:** `u_press_count` presses in `u_presses`, newest first: place in the box, age, seconds since it was let go, light gap and size of the device, and a number. `u_press_info` says how much is going on ([field.glsl](../resources/shaders/effects/field.glsl)). It never learns which key it was.  
**Keys and buttons:** `ReactiveInputManager` reads them only while such a look plays, and only from the ticked devices; `Presses` keeps the 32 newest. Never save, log or send a press.  
**Library category / AppData content:** Reactive (`effects/reactive/*.fs`).

**Spatial Anchor:** ignored — the light starts at the key.

## Ambilight engine (Screen Mirror)

**Player codec** registered at Load via `RegisterScreenMirrorEngine()`.  
Library category **Ambilight**. No Effect Library content folder.

**GPU vs CPU:** DXGI capture + quality downscale are GPU (D3D11). The captured picture goes to the effects' QRhi, where `layers/screen_mirror.frag` does the plane UV, zones, reach/falloff and grade, for the lights and the room grid. On the CPU stay the travel delay (each light keeps its last few colours and shows the one that has reached it), mixing several screens, and smoothing. Default capture quality is **1080p** so DXGI GPU-scales before CPU readback; **Native** is opt-in for full-res.

**Overlay:** stacked plane atlas, scaled to the nearest pixel, up to 4 planes, up to 640×360 each. It shows the newest picture: travel delay and smoothing are for the lights only.

**Reach / wave origin:** always each **display plane’s centre**. Screen Mirror does **not** use the stack Spatial Anchor (explicit LED-frame exception alongside Reactive). That control is for Volume / Audio / Media / Shader Field / Movie Sync / Minecraft (and for `sample: room` occupancy).

**Screen UV (`smMapToScreen` in `layers/screen_mirror.frag`):** **outside / convex** sphere map (Newell dual with `pz − 1`) from the plane centre — light reads as an extension of the screen pushing **out** into the room (not a concave cave into mid-frame). Trade-off: clips that dive *into* a tunnel will feel wrong; ambilight is meant to send light out from the glass, not recreate into-the-screen perspective. Reach / falloff owns 360° brightness; wave / time-to-edge still adds travel delay.

## Movie Sync engine

**Player codec** registered at Load via `RegisterMovieSyncEngine()`.  
Content: `movie-sync/effects/`. VLC: sidecars beside the video. Streaming: cue files in `movie-sync/streams/`, timing from the browser extension over `127.0.0.1:27180` ([LocalAPI.md](LocalAPI.md)); without it, Windows media controls / Linux MPRIS by title and length. The **Now Playing** panel shows artwork, metadata, the cue timeline and an activity log.

**Spatial Anchor:** follows the stack hub (same LED-frame apply as Volume / Shader Field). Action RoomBox clips use their own `origin_ref`, not the stack combo — see [effect-event-maker.md](effect-event-maker.md).

## Game engine

Minecraft under library category **Game**. Bridge mod sources: `integrations/minecraft/` (jar goes in Minecraft’s mods folder). Room Ambilight colours come from six game pictures the mod draws around the player ([MinecraftSixView.md](MinecraftSixView.md)); vitals and colours arrive through OpenRGB's SDK server ([LocalAPI.md](LocalAPI.md) §2).

**Spatial Anchor:** Minecraft sub-effects use `GetEffectOriginGrid` and follow the stack hub every LED frame.

### Stack Spatial Anchor matrix

| Engine | Stack Spatial Anchor | Notes |
|--------|----------------------|-------|
| Volume / Audio / Media (default) | Yes — origin-local UV | Incl. Neon Grid; hub at UV 0.5 |
| Volume `sample: room` | Occupancy / Scale yes (origin hub); look UV = room shell | Surface Ambient |
| Shader Field | Yes — origin-local UV | Position offset forced on |
| Movie Sync | Yes | Action clips: own `origin_ref` |
| Minecraft (Game) | Yes | |
| Screen Mirror | No | Reach = display plane centres |
| Reactive | No | Device / key space |
| Unlocked volume gizmo | Gizmo owns origin until locked | LED loop skips yank |

## GPU push (what runs where)

| Path | GPU | Notes |
|------|-----|--------|
| Volume / Audio / Media / Reactive LEDs | Yes | The author's shader, then `layers/volume.frag` (finish, bands, patterns) |
| Shader Field LEDs | Yes | Projection too (`layers/frame.frag`) |
| Ambilight LEDs | Yes | `layers/screen_mirror.frag`; travel delay and smoothing on the CPU |
| Minecraft LEDs | Yes | `layers/minecraft.frag`; Room Ambilight sends only the texels the lights use |
| Game wrapper LEDs | Yes | `layers/game_wrapper.frag`; the game's calls are sorted into sources on the CPU |
| Emitter + relay receivers | Yes | `effects/relay.frag`, with the same light model as the Real light room grid (`room_light.glsl`). Rays against props and walls are worked out only when something moves |
| Action effects with a shader | Yes | One draw per clip for all devices |
| Action `.fx` scripts | Yes — scripts are translated to GLSL at load | Clips of one frame go together (`ActionClipBatch`). Per-LED inputs (axis, world sample, `sample_axis`) are built on the CPU. The CPU interpreter fills in without the GPU and while a script's shader compiles |
| Action Media LEDs | Yes | NEAREST + alpha; the brightest of each column for 1D |
| Patterns strip bake | Yes | 512×1, used by every layer shader |
| Room grid | Yes | The same layer shaders. At most a frame or two old while running; a still preview waits for its own picture |
| Editor timeline thumbnails | Effects with a shader: yes | Scripts and media: CPU |
| Ambilight capture | DXGI GPU | GDI, Linux and macOS grab on the CPU |

**Frame rules:** every effect frame and Action frame runs inside an `EffectGpu::FrameScope`. All GPU jobs of the frame are drawn together on the effects thread, all points into one picture that is read back once, so ten layers cost about one wait, not ten. Running layers take the newest finished colours and never wait; results are keyed to the exact sample points, so one never lands on another point set.

**Game wrappers** (per-vendor SDK proxies): OpenRGB SDK `:6742` packet **12** → `GameLightingBridge` → **Game wrapper capture**. The wrapper DLLs live in [OpenRGB3DSpatialGameWrappers](https://github.com/Wolfieeewolf/OpenRGB3DSpatialGameWrappers) (Razer / amBX / Logitech / LightFX / iCUE working; MSI not started). See [`GAME_WRAPPERS.md`](GAME_WRAPPERS.md).

## Quick chooser

```text
Soft 3D density / plasma / shells     → Volume
2D shadertoy-like look into the room  → Shader Field
Image / GIF / texture projection      → Media
Beat / FFT driven fields              → Audio
Desktop / monitor glow                → Ambilight
Light from keys and buttons           → Reactive
Film / streaming cues and looks       → Movie Sync (movie-sync/effects, movie-sync/streams)
Minecraft world colours and vitals    → Game
Chroma / amBX SDK proxy capture       → Game (Game Wrappers)
Timed trigger actions                 → Triggers (triggers/effects)
Strip chase / comet colormap          → Patterns (effects/patterns)
```
