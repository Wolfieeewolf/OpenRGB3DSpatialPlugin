# Game bridge measurement (Minecraft / telemetry)

This document covers **game-facing** coordinates and scale — how RoomGrid data from the plugin reaches the Minecraft sender mod and other telemetry consumers.

**Status:** alpha contract notes, not a support matrix. The bridge is exercised mainly on **vanilla**; modpacks, shader packs and large Picture / Read-back sizes are largely untested and can stutter or break. The plugin as a whole is still alpha (get paths working, polish later) — see the [Minecraft README](../integrations/minecraft/README.md) and root [README](../README.md).

**Read first:** plugin-internal rules (viewport, effects, spacing, reference points, grid) live in [`PluginSpatialMeasurement.md`](PluginSpatialMeasurement.md). Game bridges must not introduce a second mm/grid story. Fix plugin consistency there before tuning Minecraft alignment here.

**Goal:** predictable mapping from plugin RoomGrid → game world colours. No extra unit hops at the mod/plugin boundary.

---

## 1. Units at the bridge (summary)

Plugin side (see plugin doc for detail):

| Layer | Storage | Rule |
|--------|---------|------|
| Manual room size | mm in UI / layout JSON | → grid via `MMToGridUnits` |
| LED spacing | `spacing_mm_*` | mm between LEDs |
| Grid pitch | `grid_scale_mm` | mm per grid unit |
| Published room config bounds / origins | **grid units** | Same RoomGrid frame as effects |

Game side (this doc):

| Layer | Rule |
|--------|------|
| Minecraft blocks | `mm_per_block = 1000 / blocks_per_meter` |
| `room_to_world_scale` | blocks per grid unit (derived once in plugin) |

---

## 2. Three coordinate spaces (do not mix)

**Room Ambilight** colours each LED from an **eye-centred cube** of six game pictures drawn around the player (see [`MinecraftSixView.md`](MinecraftSixView.md)), sent to the plugin through OpenRGB's SDK server as sparse LED frames ([LocalAPI.md §2](LocalAPI.md)). Telemetry JSON carries vitals/damage/pose only.

### RoomGrid (plugin — see PluginSpatialMeasurement.md)

- **Origin:** front-left floor corner (`grid.min_x/y/z`, usually `0,0,0` for manual room).
- **+X:** right (room width).
- **+Y:** up (floor → ceiling).
- **+Z:** toward back wall (depth).
- **LED positions / effect samples:** grid units in this frame.

### PlayerLocal (per frame, from the player's heading)

- **+X:** player right, **+Y:** up, **+Z:** forward (horizontal; looking up or down does not tilt the room).
- `heading_offset_deg` carries **Facing** (Room Ambilight setting): 0 = room forward is the room's −Z; "Toward a display" = the angle from the effect origin to that display's centre (right of −Z is positive). The plugin turns LED directions by it before publishing them (`RoomSampleFrameProtocol::ApplyHeading`; overlay `u_mc[18]`), so the published directions already include it. Position offsets stay 0.

### GameWorld (Minecraft)

- **+X:** east, **+Y:** up, **+Z:** south.
- The six pictures are drawn from the player's **eyes** (also in third person).

**Pipeline (Room Ambilight):**

```
LED (RoomGrid) → direction from effect origin → cube face/uv (published LED direction)
  → mod turns it with the player's heading → projects it into the six game pictures
  → picture pixel colour → sparse frame texel → plugin nearest-texel LED colour
```

Shared helpers: `mcRoomSample` in `resources/shaders/layers/minecraft.frag` (plugin); `RoomSampleCubemap`, `SixViewCapture` (mod).

---

## 3. Reference point vs effect origin

| Concept | Where set | Used for |
|---------|-----------|----------|
| **Reference point** | Object Creator → Reference Point (place at **eye height** where you stand) | Anchor for “where you stand” in the room |
| **Effect origin** | `GetEffectOriginGrid()` = reference + % offset on half room size | Minecraft mapping origin in the room config |
| **Effect offset %** | Effect settings (`effect_offset_x/y/z` ÷ 100 × half room) | Fine-tune without moving reference point |

Room Ambilight expects: **reference point at eye height**, effect **3D origin** on that reference, then **stand there in-game**. The pictures are drawn from the **player's eyes**, so ceiling and wall LEDs line up with what you see.

Published to mod (`RoomSampleConfigPublisher`):

- `room_min/max_*`, `effect_origin_*`, `room_to_world_scale` (§4) — kept in the header; the LED directions already carry them
- Important texel flats (LED directions; count in reserved[0..3])
- Option bits reserved[8..11] (`kOptSixView` = 2), picture size reserved[24..27], read-back size reserved[28..31]; reserved[4..7] and [12..23] unused
- `heading_offset_deg` = Facing; `pos_offset_*` always 0

Plugin UI knobs for Room Ambilight: **Facing**, **Picture size**, **Read-back size**.

---

## 4. Minecraft scale chain (one path)

Plugin (`MinecraftGame::ComputeRoomToWorldScale`):

```
blocks_per_m     = from mod telemetry (config `blocksPerMeter`, default 1: the game's 1 block = 1 m)
mm_per_block     = 1000 / blocks_per_m
grid_units_per_block = mm_per_block / grid_scale_mm
room_to_world_scale  = 1 / grid_units_per_block   // blocks per grid unit
```

**Sanity check (typical setup):**

- `grid_scale_mm = 10`, `blocks_per_m = 1` → `mm_per_block = 1000`
- `grid_units_per_block = 100` → `scale = 0.01` blocks/grid unit
- One grid unit = 10 mm = 0.01 blocks → 1000 mm/block ✓

Room Ambilight uses directions only (an LED shows what is in its direction from your eyes), so the scale does not change its colours; it stays in the header for consumers that need distances.

If this chain is wrong anywhere, alignment drifts uniformly (scale) or along one axis (origin / standing spot).

---

## 5. Room Ambilight cube (room config and frames)

1. Plugin builds the config (`RoomSampleConfigPublisher`); the mod asks for it through OpenRGB's SDK server (`GetConfigForMod`, only sent again when it changed):
   - Cube dims: `size_x == size_y == face` (fixed `kCubemapFaceSizeMax` = 512: direction precision), `size_z == 6` (`kFlagCubemap`)
   - Important texel flats (LED-mapped uv/face indices), even-strided when over `kMaxImportantCells` (65536)
   - Six-view options, picture size, read-back size
2. Mod fills **only** those important flats from the six game pictures and sends a **sparse** frame (`kFlagSparseLedTexels`, one SDK packet): `uint32 count` + `count × (uint32 flat, u8 r,g,b,a)`. Dense `face²×6×4` and LZ4 payloads are **not** used. Frame header reserved[0..11] carries live stats: game fps, pictures per second, ms per picture ×100, picture size (uint16 each), read-back KB/s (uint32).
3. Plugin keeps the sparse list of colours; on the GPU each LED looks up the **nearest** texel for its room direction (`mcRoomSample`). The room grid gets the dense cube. Empty gaps (stride / dense wallpaper matrices) borrow the nearest filled neighbour before painting black.

Flat index (face order +X, −X, +Y, −Y, +Z, −Z):

```
flat = (u * face + v) * 6 + face
```

**Contract:** Fabric mod ≥ **0.12.0** (OpenRGB SDK link), plugin accepts **sparse-only** frames. Do not reintroduce dense/LZ4 dual-format loaders.

---

## 6. Known alignment pitfalls

### A. Reference point height

Plugin reference points and effect origins are at **eye height**; the pictures are drawn from the player's eyes. Symptom of a wrong height: consistent up/down shift → put the reference point at your real eye height.

### B. Standing spot / facing

Straight ahead in the game is the room's −Z, unless **Facing** is set to a display (for an angled or off-centre monitor). Stand on the reference point; a left/right or depth miss usually means the reference/origin is wrong, or Facing should point at the screen you play on.

### C. Bounds source

Room config bounds use `grid.min/max` from layout (manual room or LED AABB). LED strips must sit in the same coordinate frame as the reference point.

### D. Multiple spacing paths

LED layout uses `spacing_mm_*` + `grid_scale_mm`. Room manual size uses `width_mm` etc. Both must use the **same** `grid_scale_mm` or grid units won't match physical mm.

### E. Black bands on dense LED matrices

Wallpaper Engine–style displays can exceed the unique-texel budget. The publisher **even-strides** important cells; the reader **neighbour-fills** gaps. Rebuild plugin + mod together after LED-count changes. Symptom: horizontal black stripes → check important count vs LED count in plugin logs.

---

## 7. Calibration checklist

1. Set **manual room size** to measured mm (W×H×D).
2. Set **grid scale mm** (e.g. 10) once; don't change without relayout.
3. Place **reference point** at your physical spot at **eye height** (in front of screens).
4. Set effect **3D origin** to that reference (Minecraft effect UI).
5. In game: stand at the same spot; face your screens.
6. Tune Room Ambilight **Facing**, **Picture size** and **Read-back size** in the plugin as needed.
7. Confirm published `room_to_world_scale` matches §4 (≈**0.01** for 10 mm grid, 1 block/m).
8. Confirm mod version ≥ **0.12.0** and OpenRGB's SDK server is running (SDK Server tab → Start Server).

---

## 8. Code map (game bridge)

| Concern | Primary files |
|---------|----------------|
| Plugin mm/grid (do not duplicate) | [`PluginSpatialMeasurement.md`](PluginSpatialMeasurement.md), `shared/zones/GridSpaceUtils.cpp` |
| Space helpers | `shared/SpatialSamplers/SpatialBasisUtils.h` |
| MC scale publish | `engines/game/Minecraft/MinecraftGame.cpp` (`ComputeRoomToWorldScale`), `engines/game/Game/RoomSampleConfigPublisher.cpp` |
| Protocol / flags | `engines/game/Game/RoomSampleFrameProtocol.h` |
| OpenRGB SDK link (mod) | `integrations/minecraft/.../OpenRGBSdkLink.java`, `RoomSampleFramePacker.java`, `RoomSampleConfigReader.java`, `OpenRGBSenderMod.java` |
| SDK packets in (plugin) | `OpenRGB3DSpatialPlugin::OnSDKCommand` → `GameTelemetryBridge::HandleSdkCommand`, `engines/game/Game/RoomSampleFrameDecoder.cpp` |
| Six game pictures (mod) | `SixViewCapture.java`, `SixViewHook.java`, `mixin/GameRendererSixViewMixin.java`, `RoomSampleCubemap.java` |
| Frame sample → LED | `resources/shaders/layers/minecraft.frag` (`mcRoomSample`), filled by `MinecraftGame::FillLayer` |

**Rule for changes:** plugin distances stay in the plugin doc; this file only adds the **single** `room_to_world_scale` step, PlayerLocal/GameWorld transforms, and the cube frame contract.
