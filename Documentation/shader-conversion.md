# Shader conversion playbook (1D / 2D / 3D)

Room-scale 3D LED effects are rare compared to WLED matrix (2D) and 8³ LED cubes. This plugin’s edge is **Spatial Anchor + the real `volumeMain` at every LED + the same look on the room grid + pattern kernels at full size in the room** — not copying cube demos.

**Engine contracts (authoring rules):** [effects-engines.md](effects-engines.md) — read that first when adding or converting an effect.

## Contracts (lanes → engines)

| Lane | Entry point | Engine |
|------|-------------|--------|
| **Pattern** | a few lines that set `k` (-1 dark .. 1 bright) and `tone` (place on the colours) | Patterns — `effects/patterns/*.kernel` |
| **2D** | `spatialMain(out, frag_coord)` + `u_time` / `u_resolution` / `u_params[0..3]` | Shader Field — `effects/shader-field/*.fs` |
| **3D** | `volumeMain(out, p01)` soft field | Volume — AppData `effects/volume/<id>.fs` (or audio/media) via `engines/folder-volume` |

Also: **Media** / **Audio** (Volume host + texture or FFT), **Reactive** / **Ambilight** (player codecs), **Games** (programmed packs). Details in [effects-engines.md](effects-engines.md).

## Triage

When porting external shaders, reject: `iChannel`, `iMouse`, raymarch, audio/webcam. Prefer soft plasma / noise / ripples / aurora for 2D; chase or comet for a pattern; true density fields for 3D.

## Licences

Using an idea or technique from another shader is fine. Copying its code is not, unless its licence allows it:

- **Shadertoy** shaders are licensed CC BY-NC-SA 3.0 unless the author states otherwise. That licence is not compatible with this project (GPL-2.0-or-later), so do not copy their code. Write your own version of the effect, or use a shader whose author gives a permissive licence (MIT, BSD, CC0, public domain).
- When a file contains code from another project, add a header line naming the source, the author and the licence, for example `# Source: <url> by <author> (MIT)`.

## Adapters

**Shadertoy → 2D:** `mainImage` → `spatialMain`; `iTime` → `u_time` (both are seconds; ours is Speed-scaled, so Speed 100 matches Shadertoy and Speed 0 freezes); `iResolution` → `u_resolution`; map look to zoom/contrast/hue/detail (`u_params[0..3]`). Drop the file in `effects/shader-field/`. Plugin strips `#` / `key: value` headers via `LoadShaderBodyFromPath` before compile.

**Room fill:** LED UV is a **square** occupancy domain (Floor / walls), not the 16:9 overlay atlas. Prefer `vec2 p = (uv - 0.5) * (2.0 * zoom)` — do **not** multiply by `u_resolution.x/y` aspect (that darkens the room sides). Soft radial fades, if any, start past `r ≈ √2`. Same rule as Volume’s `(p01 - 0.5) * 2.0`.

**2D → 3D (only soft fields):** replace UV with a plane from `p01` (e.g. `p01.xz`); output intensity in R (optional palette in G). Install under AppData `effects/volume/` for **Volume** (or `effects/audio/` / `effects/media/`) with a FolderVolume `class:` header — not under the plugin `engines/` tree.

**Strip or matrix → pattern:** drop a `effects/patterns/<name>.kernel` file with `name:`, `index:` and `colors:`. Its lines run at every light with `s01` (along the way it runs), `t01` (up), `u01` (away from the wall), `q` (the place itself, for noise), `r` (how many repeats), `gap` (between two lights) and the clocks `ph` and `tsec`; the presets README lists them all. Use `vfxHash…` and `vfxNoise3` for random numbers.

**Pattern labels:** a combo fed by `pattern:` lines in the effect `.fs` file. Order is the saved index. Text after `|` is the item tooltip.

## Shared VFX helpers

Engines inject [`vfx.glsl`](../resources/shaders/effects/vfx.glsl) before author bodies. Use for hologram / magic / smoke language without reinventing soft blobs:

| Helper | Use |
|--------|-----|
| `vfxDetailWidth(detail01)` | Map Detail 0..1 soft → sharp (mid ≈ old Detail 100) |
| `vfxCoreRim` / `vfxShell` / `vfxStreak` | Bright core + rim / motion streaks |
| `vfxSd*` (sphere/box/torus/capsule/plane/octa/hex) | SDF features in room space |
| `vfxSmoothMin` / `vfxRot*` / `vfxDomainWarp` | Blend / spin / smoke warp |
| `vfxFbm3` / `vfxRidge3` / `vfxCurl2` | Smoke / twist motion |
| `vfxEnvOnce` / `vfxPulse01` / `vfxHeatRgb` / `vfxPalette3` | Timing + colour language |

Action Editor effects with a `shader:` compile through the Volume field engine and can call these helpers too.

## GPU vs CPU

All light colours and the pattern kernels run on the GPU through Qt's QRhi (Direct3D 11, Metal or Vulkan); the engine adds the `#version` line. Author `.fs` bodies must not include `#version` or legacy GLSL (`texture2D`, `attribute`, `varying`, `gl_FragColor`). Do not use GLSL reserved words as identifiers (`layout`, `packed`, `flat`, `shared`, ...) — rename them (e.g. `place`, `pack_val`, `y_fall`).

GPU for room fields, audio ones included, runs through `shared/gpu/GpuField` (fail closed without the GPU: no parallel CPU formula for the same look). For random numbers use `vfxHash11` / `vfxHash21` / `vfxHash31` and `vfxNoise3`: a home-made `fract(sin(x) * 43758.5)` gives another pattern on each graphics API.

**Screen Mirror / Ambilight split:**

| Stage | Where | Notes |
|-------|--------|--------|
| Desktop duplication | **GPU** (DXGI D3D11) | Prefer SDR BGRA; HDR formats refuse → GDI |
| Capture downscale | **GPU** (D3D11 blit) when quality &lt; native | Cap (default 1080p) before CPU readback; publish the just-written staging buffer (Flush+Map) so LEDs are not stuck one present behind |
| Full-res Native / GDI / Linux·mac grab | **CPU** | BitBlt or `QScreen::grabWindow` + box scale |
| Plane UV, zones, falloff, grade | **GPU** (`layers/screen_mirror.frag`) | Lights and room grid alike |
| Travel delay, mixing screens, smoothing | **CPU** | Each light's own last colours |
| Viewport plane preview | **GPU** (upload of the same frame) | Display only |

Reach and travel always radiate from **each display plane's centre** (not the layer Spatial Anchor); screen UVs always come from that plane. Span/falloff/time-to-edge use the live grid AABB × `grid_scale_mm`. The CPU also keeps **analysis** (FFT / bands / onset in `AudioInputManager`) and game telemetry; what follows from it for each light is in the layer shaders.
