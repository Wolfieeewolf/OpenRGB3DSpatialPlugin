# Game wrapper fidelity: index and combined gap list

Goal: each vendor shim behaves 1:1 like the real SDK from a game's point of view. Only after that do we
re-render ("remix") effects in 3D. Each lane has its own checklist next to its sources; this page is the
index and the cross-vendor priorities. Reports were written 2026-12-16; counts are row scores in each file.

| Lane | Checklist | Rows | MATCH | PARTIAL | DIFFERENT | MISSING | UNKNOWN |
|---|---|---|---|---|---|---|---|
| Razer Chroma | [razer/FIDELITY.md](../integrations/game_wrappers/razer/FIDELITY.md) | 91 | 29 | 27 | 17 | 11 | 7 |
| amBX | [ambx/FIDELITY.md](../integrations/game_wrappers/ambx/FIDELITY.md) | 124 | 46 | 32 | 19 | 19 | 8 |
| Logitech LED | [logitech/FIDELITY.md](../integrations/game_wrappers/logitech/FIDELITY.md) | hand-written | most core API | zones, effects, target device | intended differences | G-keys | timing, SDK version |
| Alienware LightFX | [lightfx/FIDELITY.md](../integrations/game_wrappers/lightfx/FIDELITY.md) | 47 | 21 | 7 | 5 | 5 | 9 |
| Corsair iCUE (CgSDK) | [icue/FIDELITY.md](../integrations/game_wrappers/icue/FIDELITY.md) | 35 | live + CgCueMap (Chernobylite); checklist rows partly stale | | | | |

## Cross-vendor themes

1. **Timed / animated effects are flattened.** Razer WAVE/SPECTRUM/BREATHING/REACTIVE, LightFX MORPH/PULSE,
   amBX fade time and waveforms. Logitech flash/pulse now animate. Fix once as a shared "effect intent" layer
   in the plugin so every vendor reuses it (also the base for 3D remix).
2. **"Clear / off" semantics.** Razer `CHROMA_NONE` never clears; LightFX brightness 0 is promoted to 255;
   amBX suspended movies keep lighting. Lights must go off when the game says so.
3. **Fake device enumeration.** LightFX and Logitech report one virtual device / made-up values. Check
   which games branch on this.
4. **Source tag is 24 bytes.** `lfx:<exe>` / `logi:<exe>` truncate long exe names; widen or hash.
5. **Newer game builds bypass the shim** (Razer `RzChromatic*.dll`). Check each lane's current DLL names.
6. **Unknown real behaviour** is mostly timing and arbitration. Capture logs from real games
   (`%TEMP%\openrgb_gw_capture_<exe>_<pid>.log`) settle these better than more docs.

## Suggested fix order

1. ~~Razer: `CHROMA_NONE` clear; CUSTOM2 + Key overlay; `RzChromatic*` + 17 exports; stricter null/unknown ids.~~
   **Landed 2026-12-18** (Cursor). Timed WAVE/BREATHING/etc. still flattened — plugin remix later.
2. amBX: apply fade time and update properties on the C-SDK route; handle suspended movies; widen rumble speed
   and waveform ids. Coordinate with whoever is testing amBX first.
3. ~~LightFX: MORPH/PULSE + secondary; brightness-0 = off; source-tag hash truncate; BUFFSIZE.~~
   **Landed 2026-12-18** (Cursor). Actions advance on `LFX_Update` (game must keep calling Update).
4. ~~Logitech: honour `SetTargetDevice` on zones; keyboard zone columns; G-keys/logo/badge → Keypad channel.~~
   **Landed 2026-12-18** (Cursor). Mouse zone ids still collapsed to one colour.
5. ~~iCUE: semantic frame + tee shim + Chernobylite.~~ **Landed** (SemanticCue type 4 + `CgCueMap`).
   Optional: more game JSON maps; capture FC5 / Division 2 import tables when installed.

Shared: `common/gw_source_name.*` — 24-byte GW01 source tags hash-truncate long exe names (`logi:…#abcd`).

## Test titles with installed shims (2026-12-16)

- Race The Sun: LightFX x64 shim installed next to the exe.
- Terraria: Logitech Win32 shim installed (also ships `CUESDK_2015.dll` and references Razer Chroma).
- Overlord / Overlord II: amBX (Overlord II is listed as LightFX in an archived community DB, but its
  binaries contain no LightFX strings).
