# Plugin spatial measurement contract

This document is the **single source of truth for the OpenRGB 3D Spatial plugin itself** — viewport, layout, effects, LED spacing, reference points, display planes, zones, and spatial lighting.

**Prerequisite for game bridges:** internal plugin math must be consistent here first. Minecraft / telemetry mapping is documented separately in [`SpatialMeasurement.md`](SpatialMeasurement.md) and must consume values produced by this contract without re‑inventing conversions.

**Goal:** one metric story inside the plugin — **1 mm in the UI = 1 mm in stored layout data = predictable grid units at runtime**. No ad‑hoc `/100` for distance, no mixed cm/m, no feature-local unit hacks.

---

## 1. Two layers: millimetres and grid units

The plugin uses **millimetres (mm)** for human-facing distances and **grid units** for runtime spatial math.

| Layer | Role | Examples |
|--------|------|----------|
| **mm** | UI spinboxes, JSON fields labelled mm, physical sizes | Room W×H×D, LED spacing, display plane size, spatial-light reach |
| **Grid units** | Positions, bounds, effect sampling, viewport scene graph | `transform.position`, `LEDPosition3D.world_position`, `GridContext3D.min/max`, `LightSet.points` |

**Exactly one conversion pair** implements the mm ↔ grid relationship:

```
grid_units = mm / grid_scale_mm
mm       = grid_units * grid_scale_mm
```

Functions: `MMToGridUnits`, `GridUnitsToMM`, `SafeGridScaleMm` in `shared/zones/GridSpaceUtils.cpp`.

Constants: `DEFAULT_GRID_SCALE_MM` (10), `DEFAULT_ROOM_SIZE_MM` (1000) in `shared/zones/GridSpaceUtils.h`.

Rules:

- **Convert at boundaries** (UI load/save, mm-labelled settings entering spatial code). Do not convert twice.
- **Never** embed `* 10`, `/ 10`, `* 1000`, or `/ 1000` for spatial distance except inside `GridSpaceUtils`.
- **`grid_scale_mm`** is always **10**: mm per **one** grid unit (`OpenRGB3DSpatialTab::kWorldUnitMm`). A layout saved with another value (from before v0.4.0) is refused. The **Grid spacing** setting (`line_spacing_mm`) is something else: only the floor grid lines and the snap step.

Percent sliders (`/ 100.0f`) are for **normalized parameters** (effect offset %, brightness, audio EQ) — not for mm.

---

## 2. RoomGrid — plugin coordinate frame

All plugin spatial subsystems share **one architectural frame** called **RoomGrid**:

| Axis | Direction |
|------|-----------|
| **Origin** | Front-left floor corner |
| **+X** | Right (room width) |
| **+Y** | Up (floor → ceiling) |
| **+Z** | Toward the back wall (depth) |

The room is this box, always:

```
min = (0, 0, 0)
max = MMToGridUnits(width_mm, height_mm, depth_mm)
```

The room size in the UI is **always mm** (`GridSettingsPanel`: “Width (X, mm)”, etc.). Layout JSON stores them under `room.width`, `room.depth`, `room.height` as mm floats.

**Do not** re-map RoomGrid to Unity/Unreal/Minecraft axes inside plugin code. Game bridges convert *out* of RoomGrid at the telemetry boundary only.

---

## 3. What each subsystem stores

### 3.1 Grid settings

| Field | Unit | Meaning |
|-------|------|---------|
| `grid_scale_mm` | mm | Millimetres per one grid unit, always 10 |
| `line_spacing_mm` | mm | **Grid spacing**: floor grid lines and snap step; moves nothing |

### 3.2 Controllers and LEDs

| Field | Unit | Notes |
|-------|------|-------|
| `ControllerTransform.transform.position` | grid units | RoomGrid placement |
| `ControllerTransform.transform.rotation` | degrees | Dimensionless |
| `ControllerTransform.transform.scale` | dimensionless | Scales local LED layout around strip centroid |
| `led_spacing_mm_x/y/z` | mm | Distance between adjacent LEDs when generating layout |
| `LEDPosition3D.local_position` | grid units | After spacing conversion |
| `LEDPosition3D.world_position` | grid units | After transform (rotate/scale/translate) |

**Physical controller layout path:** `GenerateCustomGridLayoutWithSpacing` multiplies cell indices by `MMToGridUnits(spacing_mm_*, grid_scale_mm)`.

When `spacing_mm_*` is unset (≤ 0.001), layout uses **1.0 grid unit** per cell step — physically equal to **`grid_scale_mm` mm** between LEDs.

**Virtual controller path:** `CellGridPointMm` accumulates per-column/per-row/per-layer sizes in **mm**, then `MMToGridUnits` once per LED.

**World update:** `ControllerLayout3D::UpdateWorldPositions` — local → scale → rotate → add controller position. All in grid units.

### 3.3 Reference points

| Field | Unit |
|-------|------|
| `VirtualReferencePoint3D.transform.position` | grid units |

Reference points are RoomGrid positions. Effect origin modes (`REF_MODE_ROOM_CENTER`, custom point, LED centroid, etc.) resolve to grid units via `SpatialEffect3D::GetReferencePointGrid` / `GetEffectOriginGrid`.

Stack **Spatial Anchor** is applied every LED frame (and on combo change) to Volume (incl. Neon Grid), Audio, Media, Shader Field, Movie Sync, and Minecraft. **Exceptions:** Ambilight (the light starts at the screens), Reactive (device/key space), and unlocked volume gizmos (gizmo owns origin until locked). `sample: room` looks keep room-shell UV but still use the hub for Scale / occupancy. At **Scale 100%**, half-extents reach the farthest room face — changing the hub recentres UV (0.5) while the lit box still fills the room; use Scale &lt; 100% or Position offset for a tight translate. Full matrix: [effects-engines.md](effects-engines.md) (Stack Spatial Anchor matrix).

Effect offset sliders are **percent of half room size in grid units** (`effect_offset_x/y/z / 100 * half_w/h/d`) — not mm.

### 3.4 Display planes

| Field | Unit |
|-------|------|
| `width_mm`, `height_mm` | mm |
| `transform.position`, rotation, scale | grid units / degrees / dimensionless |

Viewport and spatial lighting convert plane size with `MMToGridUnits(plane->GetWidthMM(), grid_scale_mm)` at use time.

Ambilight looks see every place from the middle of each screen (`Screens`, `screenPlace` in `resources/shaders/effects/field.glsl`): in metres, x to the right, y up and z out of the screen. Position, turn and size are those of the display plane; **Reach** and the wave run from the middle of the screen to the farthest light.

### 3.5 Effects and render frame

Each frame builds one `GridContext3D` for the room in `OpenRGB3DSpatialTab_EffectsRender.cpp`. A layer gets a
grid of its own (`MakeLayerGrid` in `shared/zones/ZoneGrid3D.cpp`) only when its bounds are its target, or its
Spatial Anchor is the middle of its target. A relay's emitters share the box around them (`MakeEmitterGrid`).

LED colours are sampled at **`world_position`** (grid units): all lights an effect shows go to
`AskLights(set, time, grid)` together, their places in `LightSet::points`.

`GridContext3D` fields (`min_x`…`max_z`, `width`, `center_*`) are all **grid units**. Use `grid.grid_scale_mm` when an effect needs mm (e.g. reach, labels, UI feedback).

### 3.6 Spatial lighting

Parameters exposed as mm in UI (`glow_radius_mm`, `light_reach_mm`) convert with `MMToGridUnits` inside the engine/occluder build. Occluder geometry is stored in **grid units**.

### 3.7 Zones

`MakeZoneGrid` builds the box around the lights of a zone or device. A flat strip has no size on some
axes, so whatever divides by a span has to allow for 0 (`axis01` in `layer.glsl` gives the middle). Zone
centres are grid units.

---

## 4. Room bounds

The bounds are the room size, not where the lights are. LEDs should be placed inside this box. Effects
normalize against `grid.min/max`; a light outside it is only lit by an effect that reaches out there.

---

## 5. End-to-end flow (plugin only)

```
┌─────────────────────────────────────────────────────────────┐
│  UI / JSON (mm)                                             │
│  room W×H×D, spacing_mm_*, plane width/height, light reach  │
└──────────────────────────┬──────────────────────────────────┘
                           │ MMToGridUnits(..., grid_scale_mm)
                           ▼
┌─────────────────────────────────────────────────────────────┐
│  RoomGrid (grid units)                                      │
│  controller positions, LED world_position, reference points │
│  display plane transforms, GridContext3D bounds             │
└──────────────────────────┬──────────────────────────────────┘
                           │ all LEDs, each frame
                           ▼
┌─────────────────────────────────────────────────────────────┐
│  Effects / Screen Mirror / Spatial lighting                 │
│  sample at world_position, use grid.min/max                 │
└──────────────────────────┬──────────────────────────────────┘
                           │ GridUnitsToMM only when UI needs mm
                           ▼
┌─────────────────────────────────────────────────────────────┐
│  Labels, distance readouts, reach comparisons in mm         │
└─────────────────────────────────────────────────────────────┘
```

---

## 6. Allowed exceptions (not mm)

These are intentional and **not** spatial distance conversions:

| Pattern | Meaning |
|---------|---------|
| `value / 100.0f` on effect sliders | Percent or normalized 0–1 |
| `effect_speed / 200.0f` | Normalized effect parameter |
| Rotation in degrees | Angular, not length |
| `transform.scale` | Unitless multiplier |
| Audio/UI meters `* 1000` | Display scaling only |
| OpenRGB device brightness `/ 100` | Protocol 0–100, unrelated to layout |

---

## 7. Consistency checklist (before adding features)

1. Is this distance shown to the user in mm? → Store and label as mm; convert once with `MMToGridUnits`.
2. Is this a position in the room? → Grid units in RoomGrid; never store raw mm on `Vector3D` position fields.
3. Does the effect need a length in mm? → Read `grid.grid_scale_mm` or convert with `GridUnitsToMM`.
4. Are you adding a game bridge? → Stop at RoomGrid + published config; see [`SpatialMeasurement.md`](SpatialMeasurement.md).

---

## 8. Common pitfalls (plugin)

### A. Double conversion

Calling `MMToGridUnits` on values already in grid units (e.g. controller `transform.position`) doubles scale error.

### B. Spacing vs grid scale

LED spacing is in **mm between LEDs**. Grid scale is **mm per grid unit**. They combine only through `MMToGridUnits(spacing_mm, grid_scale_mm)`.

### C. Separate math in one effect

Effects should use `GridContext3D` bounds and `grid_scale_mm`. Avoid hard-coded “10 mm per unit” or `/ 10` in effect code — read from context.

---

## 9. Code map (plugin spatial)

| Concern | Primary files |
|---------|----------------|
| mm ↔ grid conversion | `shared/zones/GridSpaceUtils.h`, `shared/zones/GridSpaceUtils.cpp` |
| Room bounds | `OpenRGB3DSpatialTab::RoomGrid`; a target's own: `shared/zones/ZoneGrid3D.cpp` |
| LED layout + spacing | `shared/controllers/ControllerLayout3D.cpp`, `shared/controllers/VirtualController3D.cpp` |
| World positions | `ControllerLayout3D::UpdateWorldPositions` |
| Render grid context | `ui/shell/OpenRGB3DSpatialTab_EffectsRender.cpp` |
| Effect origin | `shared/effects/SpatialEffect3D` (`GetReferencePointGrid`, `GetEffectOriginGrid`) |
| Viewport room box | `ui/viewport/LEDViewport3D.cpp` (`SetRoomDimensions` mm → draw via grid scale) |
| Display planes | `shared/scene/DisplayPlane3D.h`, `shared/zones/Geometry3DUtils.h` |
| Spatial lighting mm params | `shared/SpatialLighting/RoomSpatialLightingUi.h`, `shared/SpatialLighting/SpatialLightingEngine.cpp` |
| Layout persistence | `ui/shell/OpenRGB3DSpatialTab_Layout.cpp` (`grid.scale_mm`, `room.width/depth/height`) |

**Change rule:** new spatial distance logic goes through `GridSpaceUtils` or uses `GridContext3D.grid_scale_mm`. No new standalone converters.

---

## 10. Relation to game / Minecraft doc

[`SpatialMeasurement.md`](SpatialMeasurement.md) describes **PlayerLocal**, **GameWorld**, Room Ambilight frames (sparse cubemap, through OpenRGB's SDK server), and Minecraft block scale — layers **outside** the plugin core. Those bridges must:

- Read room bounds and effect origin already in **RoomGrid grid units**
- Read `grid_scale_mm` for mm semantics
- Apply **one** external scale (`room_to_world_scale`) at the mod boundary
- Keep the Room Ambilight colour path as **sparse LED cubemap texels**

If plugin-internal distances disagree (viewport vs effect vs spacing), fix here first — game alignment cannot be stable otherwise.
