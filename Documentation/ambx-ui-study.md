# What the old amBX software can teach the plugin (study)

Written 12 December 2026 from the amBX software installed on the owner's PC (`C:\Program Files (x86)\amBX`).
Read-only study: nothing was run or changed. **No Philips art, icons, sounds or data files go into this
repository** (copyright and trademark); we take the ideas and draw our own in the OpenRGB look.

## What is there

| Part | What it was | Useful to us |
|------|-------------|--------------|
| `UserInterface/DirectControl.exe` (.NET, ~230 unique images) | The main amBX screen: room overview, scenes, peripheral setup | The room-compass layout, the device set-up page, scenes |
| `UserInterface/Scenes/Scene01-15.xml` | Saved "scenes" (plain XML) | Scene model: HSB per device + an animated hue sweep |
| `Gaming FXGen/` (DX8/9/10/OpenGL interceptors, `Fx0NN.dll`, `FxMeanColor`) | Screen-reading game profiles | Per-game screen regions → events; edge-colour ambilight |
| `Device Drivers/Philips USB/Assets/amBX_Rumbler/*.ast` | Rumble waveforms (20 ms steps, 2 channels, 0-255) | Envelope shapes for impact effects (read from the user's install only) |
| `Device Drivers/Philips USB/Effects/amBX_RGB_light/amBX_fade.fx` | The fade effect: linear 0 → 1 per channel | Confirms the player's linear fades |
| `Effects/amBX Creator.exe` | Effect editor, exports to the Control Panel | (Not studied further) |

## The amBX look

- **Room radar.** A slate-blue panel with a pale oval in the middle (you) and eight rays dividing the
  room into compass sectors (N, NE, E, SE, S, SW, W, NW + centre). Devices sit as tiles in their
  sectors. This is the picture every amBX owner remembers.
- **Device tiles** with a picture per kind: round light, three-lens wall washer (each lens lights up
  on its own), fan (spins while running), ribbed wrist rumbler, speaker + light, monitor, a seated
  figure. Each tile glows in its current colour.
- **Chamfered panels** (cut top-left and bottom-right corners), white "glass" buttons, a vertical
  section label down the side ("CONFIGURATION", "SCENE SETTINGS").
- **Colour picking** on a hue ring (donut), a hue strip and a brightness strip; values are HSB.

## The amBX set-up model

- Every device registers with a **location** (compass sector), a **height** (Top / Middle / Bottom),
  and capabilities (`enabled`, `suspended`, `healthy`, `scaling_factor` = intensity).
- Direct Control lets you **drag a device to another sector** (with a confirm), set its height and
  intensity, turn it off **for gaming only**, and run a **peripheral test** to find which is which.
- **Scenes:** each device gets one HSB colour, the whole scene a brightness, and optionally an
  animated sweep (hue start → end, intensity start → end, direction, duration in seconds). The
  shipped ones: white light, sunrise, rolling in orange, clouds passing, purple rain, fantasy,
  rainbow, animated, all fans.
- **Gaming FXGen profiles** per game exe (registry `HKCU\SOFTWARE\amBX\Gaming FXGen\Profiles`):
  each profile hooks the game's renderer and watches screen rectangles (health bar, flash, goggles,
  alarm colour…) to start and stop `.AMBX` events — e.g. low health, flash grenade, night vision,
  alarm red / yellow / blue, sprint, parachute, eagle vision. `FxMeanColor` averages screen edges.

## How it maps onto the plugin

| amBX idea | Plugin today | Suggestion |
|-----------|--------------|------------|
| Room radar with 9 sectors × 3 heights | Real-millimetre 3D layout; setup wizard measures to walls | Add a **quick place** page: drag each device into a sector and pick a height; millimetres come from the room size. Measuring stays the accurate route. Mockup shown in chat 12 Dec 2026. |
| Peripheral test | Wizard **Identify** (steady rainbow, no flashing) | Already better; keep ours. |
| "Off for gaming" per device | — | A per-device "use in games" switch for game-driven effects. |
| Intensity (`scaling_factor`) per device | — | Per-device brightness trim, applied after effects (evens out bright and dim devices). |
| Scenes (HSB per device + hue sweep) | Effect stacks / presets | An "amBX scenes" starter pack: the same nine moods rebuilt as our own presets. |
| Gaming FXGen screen regions | Room ambilight, game wrappers | Screen-region triggers (watch a rectangle, fire an effect) as a general tool, not per-game DLLs. |
| Rumble waveforms | — | Use the envelope shapes for impact / flash effects; read them from the user's install at run time or author our own. |
| Compass sectors on the wire | GW01 amBX 9×3 grid | Already matches. |
| Room radar in the capture effect | Live amBX lane (radar preview + cube → destinations) | Landed on `feature/game-wrappers`: swaps in when source/`9×3` is amBX. Quick Place wizard page still open. |
| Device = one sector + one height | Room LEDs placed like devices (15 Dec 2026) | Each LED takes the wedge it sits in seen from the Spatial Anchor (eight 45° wedges, N = front wall, corners = diagonals, distances normalised to each wall), C within ~12–30 % of the way to the walls, height band from floor/ceiling (Bottom < ~⅓, Top > ~⅔). Narrow blend only at wedge edges. No whole-room "brightest cell" wash for amBX. Preview drawn as the radar (wedges round an oval). |

## Rules

- Never ship Philips images, `.ast`/scene files, logos or the "amBX" mark as our branding.
  Describing compatibility ("plays amBX effects") is fine.
- Draw our own icons and the room radar in the OpenRGB theme (see the card-UI plan).
- Nothing flashes (photosensitivity), as in the setup wizard.
