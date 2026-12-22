# SteelSeries GameSense / CS2 GSI

**Status: on hold.** CS2 sends game state, not lighting, so it belongs in the coming **Game integrations** area, not the game wrapper panel. The listener (`engines/game/Game/Cs2GsiListener.cpp`) and this cfg are kept for that; nothing starts the listener right now, so CS2 doesn't light anything yet. The notes below describe how it worked inside Game wrapper capture.

CS2 does **not** load a GameSense DLL. It POSTs Valve **Game State Integration** JSON to a local URI. The **Game wrapper capture** effect ran `Cs2GsiListener` on `127.0.0.1:32123`, maps fields to a **1×1 event colour** (`gs:cs2`), and calls `GameLightingBridge::IngestFrame` (same path as OpenRGB SDK pkt 12). Event destinations use the shared Wash/Cue/Event map (not amBX 9×3). No SteelSeries GG, no Python process.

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

## Setup (when it returns)

Copy `gamestate_integration_openrgb.cfg` into CS2's `game\csgo\cfg\` folder and restart CS2. It posts to `127.0.0.1:32123`.

## Do not

- Require SteelSeries GG for this lane.
- Put GameSense code under `razer/` / `logitech/` / `icue/`.
- Decrypt GG binaries — SDK JSON docs + live GSI dumps are enough.
