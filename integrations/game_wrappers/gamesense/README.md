# SteelSeries GameSense / CS2 GSI

**Status:** in-plugin (no external bridge required).

CS2 does **not** load a GameSense DLL. It POSTs Valve **Game State Integration** JSON to a local URI. The **Game wrapper capture** effect runs `Cs2GsiListener` on `127.0.0.1:32123`, maps fields to a **1×1 event colour** (`gs:cs2`), and calls `GameLightingBridge::IngestFrame` (same path as OpenRGB SDK pkt 12). Event destinations use the shared Wash/Cue/Event map (not amBX 9×3). No SteelSeries GG, no Python process.

Public event vocabulary (for parity): [gamesense-sdk CS:GO doc](https://github.com/SteelSeries/gamesense-sdk/blob/master/doc/tutorials/csgo-customization-with-golisp.md).

## Priority → colour

| Priority | GSI field | Look |
|----------|-----------|------|
| 1 | `player.state.flashed` | white wash |
| 2 | `burning` | orange |
| 3 | `smoked` (strong) | grey-blue |
| 4 | `health == 0` | dark red |
| 5 | `round.bomb` planted / exploded / defused | alarm / flash / cyan |
| 6 | `round.phase == freezetime` | cool blue |
| 7 | `health` 1–100 | green → red |

## Setup

1. OpenRGB with **Game wrapper capture** on (listener starts with the effect).
2. In the effect **CS2 GSI** card → **Install CS2 cfg** (or `install_cs2_gsi.ps1` for automation).
3. Launch / restart CS2 so it loads `gamestate_integration_openrgb.cfg`.
4. Assign **Event** destinations (or Template → Event → whole room).

Idle ~20s without POSTs → `ClearSnapshot` for `gs:cs2` (room clears).

## Dev-only Python bridge

`cs2_gsi_bridge.py` remains for offline testing against `:6742` without rebuilding the plugin. **Users should not run it** — the plugin owns GSI.

## Do not

- Require SteelSeries GG for this lane.
- Put GameSense code under `razer/` / `logitech/` / `icue/`.
- Decrypt GG binaries — SDK JSON docs + live GSI dumps are enough.
