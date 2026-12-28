# Contributing to OpenRGB 3D Spatial Plugin

Contributions of all sizes are welcome, from bug reports to new effects and code changes.

- **Bugs and feature requests:** open an issue on [GitHub](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/issues/new/choose) using the template.
- **New effects:** effects are content files, not C++, and belong in the [presets repository](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPresets). See [Writing Effects](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/wiki/Writing-Effects).
- **Code changes:** fork on GitHub, branch from `main` and open a pull request. Please read the [code rules](#code-rules) and the [checklist](#before-you-open-a-pull-request) first.

## Where things live

| What | Where |
| ---- | ----- |
| Source of truth, PRs, CI, releases | [github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin) |
| GitLab mirror (read-only copy) | [gitlab.com/Wolfieeewolf/OpenRGB3DSpatialPlugin](https://gitlab.com/Wolfieeewolf/OpenRGB3DSpatialPlugin). Don't push work here; the mirror overwrites it. |
| Looks, layouts, Action tools, Movie Sync looks | [OpenRGB3DSpatialPresets](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPresets). Never add stock content to the plugin tree. |
| User guide and developer reference (grid, coordinates, sliders, engines) | [Wiki](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/wiki) |
| Contracts reviewed with PRs | [`Documentation/`](Documentation/) (table below) |

| Doc | Read it before |
| --- | -------------- |
| [effects-engines.md](Documentation/effects-engines.md) | Adding or porting a look; touching an engine (Volume / Audio / Media / Shader Field / Patterns / Reactive / Ambilight / Game) |
| [PluginSpatialMeasurement.md](Documentation/PluginSpatialMeasurement.md) | Changing layout math, mm ↔ grid units, reference points, LED placement |
| [SpatialMeasurement.md](Documentation/SpatialMeasurement.md) | Changing the Minecraft / telemetry bridge (OpenRGB SDK link, scale, mod mapping) |
| [effect-event-maker.md](Documentation/effect-event-maker.md) | Actions, Triggers, pack format, once / loop playback |
| [content-library.md](Documentation/content-library.md) | Adding a content folder or changing where files load from |
| [shader-conversion.md](Documentation/shader-conversion.md) | Porting a Shadertoy / strip / 3D shader |

## Issues

Plugin bugs, engines, UI, Screen Mirror and game telemetry go in **this repo**. Controller layouts, `.fs` / `.kernel` files, Action tools and timeline content go in the **[presets repo](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPresets/issues)**.

Use the **Bug Report** or **Feature Request** template; game-integration ideas use Feature Request. A good issue:

- covers one topic,
- includes your OS, OpenRGB and plugin versions, GPU and steps to reproduce,
- describes what you expected and what happened instead.

**Game integrations** depend on how the plugin can read the game's state (a mod, a companion app, UDP or an API). Mention what you have looked into, or say if you are not sure. Issues without the template details may be closed and reopened once the details are added. Maintainers add labels after triage (`bug`, `enhancement`, `game-integration`).

## Pull requests and AI

This plugin is built largely with AI coding tools, and AI-assisted contributions are welcome. Crediting the AI in commits (for example with a `Co-Authored-By:` line) is fine in this repository and the presets repository.

However the code was written, the contributor is responsible for it: it should be built, run in OpenRGB and understood before it is submitted.

## Code rules

### Scope

- Plugin rules cover plugin-owned code: `engines/`, `shared/`, `ui/`, the root `.pro` and plugin entry.
- Don't edit `OpenRGB/` (the upstream submodule) unless that's the point of the change.

### Engines, not one-off effects

The plugin is a **player**: library categories are engine names, and each engine plays the content files it finds.

`RegisterPlayerEngines()` (`shared/PlayerEngines.*`) registers every engine, at Load:

1. **Reactive**, **Ambilight** (Screen Mirror) and **Movie Sync**.
2. One row per `effects/shader-field/*.fs` (**Shader Field**) and per `effects/volume|audio|media/**/*.fs` (**Volume** / **Audio** / **Media**).
3. Under **Game**: the Minecraft layers (Health, Hunger, Air, Durability, Damage, Room Ambilight) and the Game wrapper.

A new look is a **file on an existing engine**. Only a new programmed Game pack gets a `Register…()` of its own there.

### Effect contracts

Full detail lives in the wiki ([Coordinate Spaces](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/wiki/Coordinate-Spaces), [Effect Controls](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/wiki/Effect-Controls), [Engines](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/wiki/Engines)). The short version:

- **Anchor:** get it from `GetEffectOriginGrid(grid)`. Where a light is in the effect comes from the layer: `FillOverlayVolumeFrame` hands the box to the shader, and `VolumePlace` (the effect's box) or `RoomPlace` (the whole room) places an author's field. Never `(x - grid.min_x) / span` by hand.
- **Units:** effects sample in grid units. For mm, use `grid.grid_scale_mm` or `GridUnitsToMM`, never a literal `10`. New distance logic goes through `GridSpaceUtils`.
- **Sliders:** Speed drives motion (`GetMotionHz`, `CalculateProgress`, `GetMotionSeconds`). Frequency drives hue cycling (`GetColorCycleHz`, `GetColorCycleSeconds`). **Size** is feature size, **Scale** is occupancy. Speed 0 freezes motion; Frequency 0 freezes hue.
- **`u_time`** is Speed-scaled seconds in every engine (Shadertoy `iTime`; real seconds at Speed 100).
- **One layer, two uses:** an effect describes what it draws as a `GpuRoomGridOverlayLayer` (`TryFillGpuRoomGridOverlayLayer`; `FillLightsLayer` when the lights need finer data than the room grid). The 3D view draws that layer at its grid points and `AskLights` / `TakeLights` draw the same layer, with the same shader in `resources/shaders/layers/`, at the lights. So a look is written once and the grid always shows what the lights do. Settings the player applies to every effect (Sampling, brightness, bands, edge fade) are in the shared code: don't repeat them in an effect.

### GPU only, no CPU fallbacks

- **All GPU drawing goes through Qt's QRhi**: Direct3D 11 on Windows, Metal on macOS, Vulkan on Linux, from one code path. Requires Qt 6.8+ with Shader Tools, built with the same Qt minor version as the OpenRGB host (CI uses 6.8). On Linux it also needs the Vulkan headers to build. No OpenGL.
- In the 3D view only `ui/viewport/ViewportRenderer.*` talks to the graphics API: scene code asks it to draw meshes, lines, dots and pictures. Its shaders are in `resources/shaders/viewport/`.
- New widgets use QRhi through `shared/gpu/GpuSupport`: check `QtMatches()` before touching QRhi, compile shaders with `Bake()`, and give every `QRhiWidget` `kWidgetApi` in its constructor (all GPU widgets in one window must use the same API, or some stay blank). Keep shaders small, with `KEEP_LOOP` on big loops: Direct3D's compiler took minutes over one that did everything. No `vec3` or `mat3` in uniform blocks.
- Effects never touch QRhi themselves: they use `shared/gpu/GpuField` (one author's shader: Volume, Screen or Strip) or, for anything else, a job for `shared/gpu/EffectGpu`. Their shaders are in `resources/shaders/effects/`.
- Volume / Audio / Media, Shader Field and the Action field engines run the author's own `volumeMain` / `spatialMain` at each light, never a baked approximation. So do the pattern kernels (`effects/patterns/*.kernel`): `PreparePattern` as another effect's colours, and the Patterns effect.
- **No effect works out light colours on the CPU.** What a frame needs once (telemetry, FFT, keys, the list of waves) is prepared on the CPU and handed over in the layer; what differs from light to light belongs in the shader. Changing `GpuRoomGridOverlayLayer` needs a full rebuild.
- **Never add a CPU formula beside a GPU path** for the same look. Without the GPU, fail closed (dark), don't fake it.
- GLSL bodies are versionless Core GLSL with no reserved words (`layout`, `packed`, `flat`, `shared`, `half`, `fixed`, `filter`, ...). Embedded GLSL raw strings stay under 16 KB each (MSVC limit); split adjacent literals if needed.

### Licences and borrowed code

The plugin is GPL-2.0-or-later, like OpenRGB, and contributions are accepted under the same licence. Ideas and techniques from other projects are welcome. Copied code must:

- come from a compatible licence: GPL-2.0-or-later, GPL-3.0, LGPL, MIT, BSD, zlib, Boost, Apache-2.0, EUPL-1.2, CC0 or public domain;
- not mix GPL-2.0-only code with GPL-3.0 or Apache-2.0 code;
- not come from code with no licence, or from Shadertoy (CC BY-NC-SA 3.0 by default; see [shader-conversion.md](Documentation/shader-conversion.md#licences));
- name its source, author and licence in a comment and in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

### No legacy or backward-compatibility paths

Don't add migration shims, dual-format loaders, fuzzy matching or "try the old key" fallbacks. Remove them when you find one, and mention it in the PR so it isn't reintroduced.

| Area | Current contract | Don't keep |
| ---- | ---------------- | ---------- |
| OpenRGB profile payload | Plugin payload **version 1** with required `layout` and `effects` objects (`effects.playing` = resume after load). Never return an empty payload; keep layers whose effect is missing | Standalone layout / effect profiles, auto-load, quick-save, parallel session files |
| Layout data | `OpenRGB3DSpatialLayout` **version 7** only. Camera isn't written and is ignored if present | Defaults for missing required fields; layout version 6 |
| Custom controllers | `OpenRGB3DSpatialCustomController` **version 1** with `spacing_mm_x/y/z`, `column_widths_mm`, `row_heights_mm`, `layer_depths_mm`, `layer_names`, `leds_per_cluster` | Alternate key names; optional-array fallbacks; `Normalize*` / `TryRead*` import helpers |
| Effect settings | Each effect's `SaveSettings` / `LoadSettings`; embedded effects **version 9** only. Room output role is `Direct` (0) or `EmitterRelay` (1) | Other versions; obsolete role ints; renamed-key migration |
| Effect UI | `EffectUiRows` + shared `ui/forms/Effect*.ui` panels | Per-effect legacy `.ui` trees or duplicate control paths |
| Presets / scripts | Current schema only | One-off `convert_*.py` / generator scripts in the repo |
| Plugin settings | `LEDSpacing` X/Y/Z in host settings JSON | Retired keys |

### Style

We follow [OpenRGB's coding rules](OpenRGB/CONTRIBUTING.md), plus a few of our own (the rules on this page). Where they differ, ours win, and the existing style in the file you're editing comes first of all.

- 4 spaces; braces on their own lines; no space before the parenthesis (`if(x)`, not `if (x)`).
- `snake_case` variables, `CamelCase` types and functions.
- Log with `LogManager`. No `printf`, `std::cout` or `QDebug`.
- Don't use `auto`: write the type (`std::map<K, V>::iterator`, `const std::pair<const K, V>&` in range-for). Lambdas are the only exception, since their type can't be written.
- File-local functions and variables are `static`. Use an unnamed namespace only for file-local types (structs, classes, enums), which can't be `static`. Named namespaces group a module (`Action`, `Trigger`, `MovieSync`) and keep its names from clashing with OpenRGB's inside the same process.
- Use indexed loops when index maths matters.
- SPDX licence identifier (`GPL-2.0-or-later`) at the top of new or substantially rewritten files.
- No debug or dead code. Before keeping a non-virtual helper, grep for call sites.
- Keep it simple (DRY, KISS, YAGNI). Comments only for non-obvious *why*, not *what*.
- User-visible text is UTF-8; prefer `QStringLiteral` with `\uXXXX` escapes for special characters in source.

### RGBController safety

Follow [`OpenRGB/Documentation/RGBControllerAPI.md`](OpenRGB/Documentation/RGBControllerAPI.md):

- Guard pointers before use (`controller`, `transform`, `virtual_controller`, `zone_manager`).
- Check `idx < zones.size()` before `zones[idx]`, global LED index against `colors.size()` before writing, and mapping index against `led_positions.size()`.
- Prefer early `continue` for invalid mappings or stale data.

### UI

**Reuse shared UI before writing new controls.**

- **UI code lives under `ui/`.** Forms go in `ui/forms/`, reusable widgets in `ui/widgets/`, effect panel wiring (`*_UI.cpp`) in `ui/effects/` (or `ui/actions/`, `ui/screen/`, … for that area), the setup wizard in `ui/wizard/`, shell in `ui/shell/`. Do not park large panel wiring or QWidget subclasses under `engines/` next to render/ingest logic — pull them into `ui/` and leave only a thin engine hook when something must stay. Update `.pro` paths and includes in the same change.
- `SpatialEffect3D::CreateCommonEffectControls` mounts the common tiles for every effect: **Settings** (`SetupCustomUI`) and **Motion** on the Look tab, **Colours** (rainbow / stops, plus the pattern kernels) and **Output** on the Colour tab, **Parts of the room** (surfaces) and **Floor, middle and ceiling** (height bands, when `supports_height_bands`) on the Room tab. Brightness and Speed move to the top of the card. Give an engine's own tiles a tab with `PluginCardSection::setTab` / `SetTabFor` (Documentation/UI-Cards.md).
- Turn on shared sections with `EffectInfo3D` flags (`supports_height_bands`, `show_*_control`); don't rebuild them in `SetupCustomUI`.
- Build effect-specific rows with `ui/widgets/EffectUiRows.h` (`NewEffectPanel`, `AppendSliderRow`, `AppendComboRow`, ...). Give rows a stable `objectName` so `EffectUiSync` can restore them after a profile load.
- Numeric settings use `EffectSliderRow` / `EffectDoubleSliderRow` (one line: slider, then the value). No bare `QSlider` + `QLabel` pairs.
- Every add / remove / edit action works three ways: mouse, keyboard and a menu. Right-click opens a menu; it never deletes instantly.
- If two effects need the same custom control, make a shared helper under `ui/` (or a thin shared header already used plugin-wide) instead of copying it.
- **No custom theme:** no `setStyleSheet` on plugin widgets and no `QPalette` overrides on panels or group boxes, so the host theme applies. Exception: cards, layer rows and status chips (controller and custom-device cards, and the UI cards in `Documentation/UI-Cards.md`, with their tiles, tabs and segmented choices) are painted with `QPainter` from the host palette via `ui/shell/PluginTheme` and may tint with its `QPalette::Highlight`.
- Keep signal connect / disconnect symmetrical for dynamic effect UI, keep list / combo / selection state in sync, and disable dependent controls when the selection is invalid.
- The main tab is `ui/forms/OpenRGB3DSpatialTab.ui`, implemented in `ui/shell/OpenRGB3DSpatialTab_*.cpp` by concern; reach widgets through `ui->…` and panel getters.

### LED output, GPU and per-frame work

These keep the LEDs at full rate while a game loads the GPU; follow them in new code.

- **LED writes go through `DeviceLedSender`** (`shared/controllers/`): `Set` per LED, `Flush` per device (or `FlushRemaining`). `Set` also keeps every light under three flashes a second (`FlashLimiter`) and returns what the light will show; there is no way to turn that off. Never call `SetColor` / `UpdateLEDs` from the effect loop or Action playback: `SetColor` waits on the device lock while the device writes. LED index lookups use `DeviceLedSender::GlobalLedIndex` / `ZoneRange` (cached zone layout).
- **Per-frame setters on the 3D view must not invalidate GPU data** (e.g. the room grid lattice keeps the extents it was built for and rebuilds only when they differ): a re-upload every effect frame stalls while a game loads the GPU.
- **Device rescans:** from OpenRGB's `DETECTION_STARTED` until the new list is attached, `DeviceLedSender::IsPaused()` is true and frames touch no controller (OpenRGB may free them).
- **GPU work of effects** happens on one thread with its own QRhi (`EffectGpu`). Frames open an `EffectGpu::FrameScope`: everything asked for in it is drawn together and read back once. A running effect gets the newest finished colours and never waits for the GPU; pass `exact`/`wait` only where last frame's answer would be wrong. Shaders compile in the background: until then a field is not ready and stays dark, and a still picture asks `EffectGpu::TakeSkipped()` whether to draw again.
- **Only on change:** data built from the LED layout keys on `ControllerLayout3D::LayoutRevision()` (plus a device-list fingerprint, see `SceneLayoutKey`); per-frame code calls `EnsureWorldPositions`, not `UpdateWorldPositions`. Room blockers come from `RoomLightScene::SharedBlockers`.
- **"No preview colour yet"** is `LED_PREVIEW_UNSET`, never a colour value.

### Game integrations

- Game mods reach the plugin through **OpenRGB's SDK server** (plugin-specific packets, `OnSDKCommand`), not a port or file of our own. `OnSDKCommand` runs on OpenRGB's SDK threads: validate input, log with `LogManager` and keep it thread-safe.
- Minecraft Room Ambilight receives a **sparse cubemap** (LED texels only) from the Fabric mod in `integrations/minecraft/`. The mod fills it from six game pictures drawn around the player ([MinecraftSixView.md](Documentation/MinecraftSixView.md)). Treat the bridge as alpha: vanilla-shaped, modpacks largely untested.

## Before you open a pull request

- [ ] Builds, and you've run it in OpenRGB (note your OS and Qt version)
- [ ] Changes stay in plugin-owned paths (no casual `OpenRGB/` edits)
- [ ] New looks are content on an existing engine; no new `Register…()` in `PlayerEngines` except Game packs
- [ ] LEDs and the grid overlay show the same thing; no CPU fallback added
- [ ] No legacy / migration paths added; any you touched are removed
- [ ] `LogManager` for logging; SPDX header on new files; file style matched
- [ ] No `setStyleSheet` or theme palette overrides on structural UI
- [ ] Null pointers guarded; zone and LED indices checked before `colors[]` / mapping writes
- [ ] Docs updated if behaviour or wording changed (engine names match `Documentation/effects-engines.md`)

## Release smoke test

Before tagging a release, or after shader, engine or timeline changes:

1. **Presets static check** (no OpenRGB needed): in the presets checkout run `python scripts/smoke_presets.py`. Add `--compile-glsl` (with `--qsb` and `--plugin`, see `--help`) to compile every shader with Qt's `qsb`.
2. **CI:** the GitHub Build workflow must be green on Windows, Linux and macOS.
3. **Manual pass with the grid overlay on:** one Volume look each of `finish: depth|hex|hsv|spiral|rgb`, one Audio look, Omni and Texture Projection, one Shader Field, one Reactive and one Screen Mirror layer, then a short timeline using Chase / Twinkle / Confetti / Blink / Alternating.
4. **Sync your data folder** from the presets repo so your AppData copy isn't older than `master`.

## OpenRGB reference docs

Upstream docs in the `OpenRGB/` submodule. The first two are binding for code style and anything touching LEDs, zones or colours; the rest matter when you document or debug hardware access.

| Doc | Use it for |
| --- | ---------- |
| `OpenRGB/CONTRIBUTING.md` | C++ / Qt style, logging, merge-request expectations |
| `OpenRGB/Documentation/RGBControllerAPI.md` | LEDs, zones, modes, `colors` layout, `UpdateLEDs` |
| `OpenRGB/Documentation/Compiling.md` | Build hints (Qt, qmake, deps) in user-facing docs |
| `OpenRGB/Documentation/OpenRGBSDK.md` | Network SDK packets and plugin IDs |
| `OpenRGB/Documentation/Common-Modes.md` | Firmware mode names, so UI wording doesn't clash |
| `OpenRGB/Documentation/UdevRules.md`, `USBAccess.md`, `SMBusAccess.md`, `KernelParameters.md` | Linux / USB / SMBus permission and detection help |

## Maintainers

**GitHub secret `GITLAB_MIRROR_TOKEN`:** a GitLab token with `read_repository` and `write_repository`, used by the **Mirror to GitLab** workflow. If the mirror job warns "HTTP Basic: Access denied", create a new token in GitLab (Preferences → Access Tokens), paste it into GitHub → Settings → Secrets and variables → Actions, and re-run the workflow.

**GitLab CI** is a backup. Build jobs stay manual unless the pipeline variable `RUN_CI=true` is set, or you start a pipeline from the web UI. Releases come from GitHub Actions on `v*` tags.

**Wiki:** edit the wiki checkout (`OpenRGB3DSpatialPlugin.wiki`) directly and push it.
