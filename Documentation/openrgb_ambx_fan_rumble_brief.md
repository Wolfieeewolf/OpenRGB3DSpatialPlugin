# Brief: fan and rumble output for OpenRGB's amBX controller

For the user to implement by hand and submit upstream. This file describes the change in
prose only. It contains no patch and no paste-ready code, because OpenRGB's `CONTRIBUTING.md`
("AI Guidelines") does not accept AI-generated submissions. You write every line yourself.

Checkout studied: `OpenRGB/` at `0589517e` (2026-12-17).

---

## 1. What exists today

Files (all in `Controllers/AMBXController/`):

| File | Role |
|---|---|
| `AMBXController.h/.cpp` | libusb driver. Holds the device handle. Has `SendPacket`, `SetLEDColor` and `SetLEDColors`. |
| `AMBXControllerDetect.cpp` | Lists every USB device with VID `0x0471` / PID `0x083F`, builds a `bus-address` path for each one and creates a controller. Registered as `"Philips amBX"`. |
| `RGBController_AMBX.h/.cpp` | The RGBController wrapper: one `Direct` mode and two zones, "Side Lights" (2) and "Wallwasher" (3). Each LED's `value` is its amBX device address. |

How the lights work:
- The constructor opens the matching device, detaches any kernel driver, turns on auto-detach,
  and claims **interface 0**.
- `SendPacket` does a libusb **interrupt transfer** to OUT endpoint **`0x02`** with a 100 ms timeout.
  It ignores the return value.
- Light packet, 6 bytes: `A1  <addr>  03  R  G  B`.
  - The addresses are `0x0B` (left), `0x1B` (right), `0x2B`, `0x3B` and `0x4B` (wall left, centre, right).
  - After each packet the driver sleeps 2 ms.
- The destructor sends black to all five lights, then releases and closes the device.

**Fans and rumble use the same USB device, interface and endpoint.** They are more device
addresses inside the same packet format. They need no new interface, endpoint or detection
change. Two sources agree on this: libambx's address table, and our own bridge, which drives
lights, fans and rumble through a single WinUSB handle on pipe `0x02`.

## 2. Fan and rumble protocol: what is known

Sources:
- **qdot/libambx**, https://github.com/qdot/libambx. BSD 3-clause, © 2007–2009 Kyle Machulis /
  Nonpolynomial Labs. It contains Python 2 code and `doc/ambx_protocol_notes.asciidoc` (v1.0, May 2009).
  Paraphrased here, nothing copied.
- **Our bridge**, `integrations/game_wrappers/ambx/mods/metamorphabet/bridge/meta_bridge.cpp`
  (its struct `AmbxUsb` talked to the kit over WinUSB; removed 2026-12-19 once the plugin drove the kit
  through OpenRGB).
- **Roger Mather's amBX notes** (microlp.co.uk/amBX), as summarised in our project memory:
  - the fans run at a fixed 9.5 V, switched by a CPU pin;
  - the rumbler has two 12 V motors, which the firmware drives in pulse bursts.

Packet layout (libambx):
- Byte 0, header. The high nibble is a 0–15 rolling sequence number. The low nibble's purpose is
  unknown, and senders always use 1. OpenRGB always sends `0xA1`, and that works for lights.
- Byte 1, device address. Byte 2, command. Bytes 3 onwards, parameters.

| Address | Device |
|---|---|
| `0x5B` | left fan |
| `0x6B` | right fan |
| `0x7B` | rumble bar |
| `0x7C` | "maybe rumble too" (unconfirmed) |

| Command | Meaning | Parameters |
|---|---|---|
| `0x03` | set value | lights: R G B |
| `0x01` | set fan speed (libambx) | 1 byte, `0x00`–`0xFF` |
| `0x72` | list with delay | 2-byte step time in ms (big-endian), then the list: up to 16 RGB triples, 48 fan bytes, or 24 rumble byte pairs |
| `0x74` | "timed sequence" | the docs name it, but their examples use `0x72`. Unresolved. |

**Conflict to settle on the hardware first.** The two sources send different fan and rumble packets:

| | libambx doc | our bridge |
|---|---|---|
| Fan | `A1 5B 01 <speed>` (4 bytes) | `A1 5B 03 v v v` (6 bytes, the light command with the speed in all three bytes) |
| Rumble | only `0x72` lists, with 2 bytes per step (right and left motor; the docs and code disagree on the order). The plain-set call is an empty stub. | `A1 7B 03 L R` (5 bytes, one byte per motor) |

**Settled 2026-12-19:** the user confirmed that the bridge's forms work on the real kit. Fans use
`A1 5B/6B 03 v v v` and rumble uses `A1 7B 03 L R`. All three devices use command `0x03`. The
libambx `0x01` fan form was not tried. T1 is no longer needed.

**Kit tests 2026-12-19** (the user's kit, one-shot WinUSB sender):
- `A1 5B 03 v v v` is the left fan and `A1 6B 03 v v v` the right. The speed is graded across 40/80/FF.
- `A1 7B 03 00 FF` and `A1 7B 03 FF FF` both rumble the left side. `FF 00` does nothing.
  The level is graded across 40/80/FF. `A1 7C 03 FF FF` also rumbles the left side.
- Comparing `00 80` with `FF 80`: the user felt the same strength and heard a slightly different sound.
- Fans at 80 and rumble at 60 were still running more than 60 s after the sender closed. There is no device timeout.
- Right motor: never felt. Also tried `7C FF 00`, `7B FF FF FF`, `7B 00 00 FF` and a `0x72` list of `FF FF`
  pairs: all left only. Roger Mather's diagrams (microlp.co.uk/amBX, rumbler interface and CPU connections)
  show two motors on separate CPU pins: 35 = right, 36 = left. Either the right motor or its wiring is faulty,
  or its selector is still unknown. Check it with Philips' own stack.
- Full sweep (18:34–18:38): addresses `8B`, `9B`, `7D` and `7A` did nothing, and `7C` mirrors `7B`.
  On `7B`, commands `02`, `04` and `05` with `FF FF` rumble the left side like `03`, and `01` does nothing.
  The first byte never did anything. libambx gives the pair order as right then left, so the best reading is
  `A1 7B 03 R L` with the right motor (CPU pin 35) dead on this kit. To confirm, measure plug pins 8 and 7
  (right motor) against 1 and 2 (left motor).
- **Final (18:48):** the rumbler connector had been plugged in upside down. With it seated correctly,
  `FF 00` rumbles the left side, `00 FF` the right and `FF FF` both. So the layout is **`A1 7B 03 L R`**:
  byte 4 is the left motor and byte 5 the right. Both levels are graded. The earlier right-motor findings
  above came from the bad connection.
- **Fork build verified (21:06):** OpenRGB built from the fork branch `ambx-fan-rumble-hardware-add-ons`
  (commit `b279a21f`), driven over the SDK (packet 1130, controller index 6) with the four keys. Left fan,
  right fan, three left rumble bursts and three right rumble bursts all worked as sent.
- **Shutdown verified (21:08):** with both fans at 128 and both rumble motors at 80, quitting OpenRGB
  turned everything off. The destructor sends the zeros.
- **Plugin path verified (21:40):** Spatial plugin `AmbxHapticsOutput` (direct in-process
  `SetDeviceSpecificConfiguration`, no SDK on the output side) fed GW01 AmbxAux frames: left/right fan,
  left/right thuds, centre road on both, both fans, then session end going still. All worked.
- Driver choice: separate levels per motor (`A1 7B 03 L R`), set by the `rumble_left` and `rumble_right` keys.

Values and behaviour:
- **Fan speed range:** one byte, `0x00` = off to `0xFF` = full. The supply is fixed at 9.5 V, so
  the firmware may only switch the fan on and off, or it may PWM it. T2 measures how many speed
  steps you can actually tell apart.
- **Rumble:** two motor levels, `0x00`–`0xFF`. There is no waveform id and no duration in the plain
  set command, so the caller shapes waveforms by sending new levels. That is what our bridge does
  (see `KitWaveShape`). Philips' named waveforms live in their HAL. The `0x72` list could play short
  shapes on the device itself, but keep that out of this merge request.
- **Update rate:** nobody documents a limit. Our bridge runs at about 25 Hz for lights and fans
  (40 ms steps) and about 40 Hz for rumble (25 ms), sending only on change, without trouble.
  OpenRGB already sleeps 2 ms per packet.
- **When updates stop:** undocumented. No keepalive is known. Lights hold their last colour, and
  fans and rumble probably do too, so a stopped caller could leave a fan running. T3 checks this.
  Either way, the driver's shutdown must turn the fans and rumble off.

## 3. API design: reach it from plugins without touching RGBController

**Finding:** plugins see only `RGBControllerInterface*`, which they get from
`OpenRGBPluginAPIInterface::GetRGBControllers()`. A plugin cannot call new methods that exist only
on `AMBXController` or `RGBController_AMBX`:
- it would have to include internal headers and `dynamic_cast` across the DLL boundary;
- that is fragile and not public API.

A `SetFan()` / `SetRumble()` method set reachable by plugins would therefore need an
RGBController interface change. That is not small, and it is not one functional area.

**Smallest option, with no core change: use OpenRGB's existing device-specific configuration.**
`RGBControllerInterface` already has three public pure virtuals:
- `GetDeviceSpecificConfigurationSchema()`;
- `GetDeviceSpecificConfiguration()`;
- `SetDeviceSpecificConfiguration(json)`.

`RGBController` stores one JSON string in the protected `configuration` member, of the form
`{"schema": {...}, "configuration": {...}}`. `SetDeviceSpecificConfiguration` then:
- keeps only the keys whose schema entry has `title` and `type`;
- calls the virtual `DeviceUpdateDeviceSpecificConfiguration()` with `DeviceMutex` held, so it is
  serialised with the light updates;
- signals an update.

The SDK network protocol carries the same call (`NET_PACKET_ID_RGBCONTROLLER_SETDEVICESPECIFICCONFIGURATION`),
so SDK clients get fan and rumble control too. For a working example, look at the Govee controller
(`RGBController_Govee.cpp`, around lines 183–345).

### What to change (4 existing files, no new files)

**`AMBXController.h`**
- Add `#define`s:
  - `AMBX_FAN_LEFT 0x5B`, `AMBX_FAN_RIGHT 0x6B` and `AMBX_RUMBLE 0x7B`. These could be entries in
    the existing address enum, but if you add them there, rename it or comment it, because the enum
    holds light addresses only.
  - The fan command byte you confirm in T1 (`AMBX_SET_FAN 0x01`, if libambx is right).
- Declare two public methods:
  - `SetFanSpeed(unsigned int fan, unsigned char speed)`, where `fan` is the device address and
    `speed` runs from 0 to 255;
  - `SetRumble(unsigned char left, unsigned char right)`, one level per motor.

**`AMBXController.cpp`**
- `SetFanSpeed` builds the fan packet in the layout from T1 (header `AMBX_PACKET_HEADER`, address,
  command, speed) and sends it through the existing `SendPacket`, with the same 2 ms sleep as
  `SetLEDColor`.
- `SetRumble` builds the rumble packet (header, `0x7B`, command, left, right) the same way.
- In the destructor, after the existing lights-off block, set both fans to 0 and the rumble to
  0/0 before the interface is released. Keep the existing lights-off code as it is.
- Use C arrays and C-style casts, and no std containers, the same as `SetLEDColor`.

**`RGBController_AMBX.h`**
- Declare the override `void DeviceUpdateDeviceSpecificConfiguration();`.

**`RGBController_AMBX.cpp`**
- In the constructor, before `SetupZones()`, build the `configuration` string. It needs a schema
  with three integer keys, `fan_left`, `fan_right` and `rumble`, each with:
  - a `title` ("Left Fan Speed" and so on);
  - `"type": "integer"`;
  - `"visible": false`. The device editor dialog skips entries with `visible == false`
    (`OpenRGBDeviceEditorDialog.cpp`, around line 129), so OpenRGB's UI stays unchanged.

  Set each key's initial `configuration` value to 0.
- `DeviceUpdateDeviceSpecificConfiguration()` does the following:
  - parses `configuration`;
  - reads the three values and clamps each one to 0–255;
  - calls `SetFanSpeed` for each fan and `SetRumble` with the rumble value for both motors;
  - only acts if `controller->IsInitialized()`.

  Two refinements:
  - **Remember the last values sent and send only the ones that changed.** Each call carries all
    keys, and USB traffic should stay low.
  - **Keep profiles clean.** `ProfileManager` saves this same string into profiles and
    `Configuration.json`, and loading a profile replays it. After applying the values, write the
    three values in `configuration` back to 0. The caller holds `AccessMutex` exclusively at this
    point, so the write is safe. A saved profile can then never start the fans. The output is
    meant to be momentary: whoever sets it owns it.
- Update the `@comment` block at the top of the file to say that fans and rumble are available
  through device-specific configuration for plugins and SDK clients.

Decided 2026-12-19: use separate keys `rumble_left` and `rumble_right` in place of `rumble`. That makes
four keys in all, and callers send all four in every call. Kit test: three left bursts, then three right,
felt as sent.

### How a plugin uses it (no internals)

1. Call `GetRGBControllers()` and find the controller whose
   `GetDeviceSpecificConfigurationSchema()` contains `fan_left`. That is feature detection,
   rather than matching on the name.
2. To drive it, call `SetDeviceSpecificConfiguration` with a small JSON object, for example
   `{"fan_left": n, "fan_right": n, "rumble": n}`.
   - Send only on change, at no more than about 25 Hz.
   - Shape the waveforms in the plugin.
3. On stop, on scene change and on plugin unload, send zeros. Don't rely on the device timing out.

### Trade-offs and what to ask upstream first

- Every set goes through JSON parsing and fires `SignalUpdate`. The network server then resends
  the full device description to SDK clients each time. That is fine at 25 Hz for 5 LEDs, but it
  is a reason to send only on change.
- This bends a mechanism meant for configuration to carry live output. Before writing the code,
  **ask CalcProgrammer1 on the OpenRGB Discord or in a GitLab issue** whether hidden,
  momentary device-specific configuration keys are acceptable for fan and rumble outputs, or
  whether they would rather design a generic "auxiliary outputs" API. The generic API would be a
  larger, separate discussion.
- One alternative was rejected: exposing the fans and rumble as extra LEDs or zones. It would
  change the UI and profiles, and any rainbow effect would spin the fans.

## 4. Test plan (your own kit, WinUSB driver installed)

Before each session:
- Stop anything else that holds the kit: Philips' `amBX_Service`, the USB HAL, our Metamorphabet
  bridge. Only one program can open it.
- Build your OpenRGB branch.

| # | Test | Pass |
|---|---|---|
| T0 | **Light baseline, before your change.** On unmodified master, run Direct mode and set each of the 5 LEDs to red, green, blue and white in turn, through the UI and the SDK. Note how it looks. Then close OpenRGB. | You have a baseline to compare against. |
| T1 | **Packet form.** Temporarily make the fan send the libambx form `A1 5B 01 FF`, with a log line. If the left fan doesn't spin, try `A1 5B 03 FF FF FF`. Do the same for rumble: try `A1 7B 03 FF FF` first. If there's no response, try a `0x72` one-step list, or `0x7C`. Remove the temporary code afterwards. | You know the fan and rumble byte layouts. Write them in the MR description. |
| T2 | **Range.** Step each fan 0, 32, 64 … 255, and the rumble the same way. | Note where each one starts (the threshold) and whether the steps are distinct or only on/off. Write that in the `@comment`. |
| T3 | **Stopped updates.** Set fan 255 and rumble 128, then send nothing for 60 s. | Note whether they hold or time out. If they hold, the plugin-side zeroing in §3 is required, so state it in the MR. |
| T4 | **Rate.** Have a test plugin or SDK script sweep the fan and rumble at 25 Hz for 5 minutes while lights run a rainbow at 30 Hz. | No USB errors in the log, no lag on the lights, no stuck values. |
| T5 | **Shutdown.** With the fans and rumble running, close OpenRGB normally, then run a rescan. | Everything is dark and still each time. |
| T6 | **Profiles and UI.** Save a profile while the fans run, restart OpenRGB and load it. Open the device editor for amBX. | The fans don't start, and the editor shows no new fields (or has its configuration box hidden, as before). |
| T7 | **Lights unchanged.** Repeat T0 on your branch, and also the per-zone and single-LED paths. Also check that hot-unplugging and replugging the kit behaves as before. | Same as the baseline. |
| T8 | **Our plugin, end to end.** Point the 3D Spatial plugin's amBX fan/rumble output at the controller and play an amBX game scene with fan and rumble cues. | The fans and rumble follow the cues and stop when the game exits. |

If you can, also build on Linux to check the udev or libusb path. If you can't, say so in the MR
and say which OS you tested on.

## 5. Merge-request checklist (from `OpenRGB/CONTRIBUTING.md`)

- [ ] Ask upstream first (§3) and link the answer in the MR.
- [ ] Fork on GitLab, create a feature branch (for example `ambx-fan-rumble`), and **never use
  `master`** as the source branch.
- [ ] **One functional area:** the four AMBXController files only. No cleanup elsewhere, and no
  restyling of existing lines.
- [ ] Rebase onto upstream `master`, never `git merge`. Squashing is recommended.
- [ ] Title starts with **`Draft:`** until T0–T7 pass. Then remove it.
- [ ] Description covers: what it adds, why plugins and SDK clients need it, the confirmed byte
  layout, the T1–T7 results, the OS tested, and the "values are momentary, not saved" behaviour.
- [ ] **Style:**
  - C-style code: C arrays, C-style casts, no `auto`, C-style indexed loops.
  - Prefer `#define`s over consts, and `unsigned char` / `int` over `uint8_t`.
  - `LogManager` for any messages, never `printf`, `cout` or `QDebug`.
  - 4-space indents. Braces on their own lines, and the braces themselves not indented.
  - `if(` with no space. Uppercase hex (`0x5B`, `0xFF`).
  - Line up `=` in assignment blocks.
  - Comment boxes in the `/*---…---*\ | … | \*---…---*/` style, ending at column 61.
  - New files would need the standard header (filename, description, original author, date,
    SPDX). This plan adds no new files.
- [ ] **No AI credit anywhere:** no `Co-Authored-By` or other AI trailers in your commits for
  this MR. You write the code, you understand it, and it's your MR. Use a commit identity and
  wording you're happy to make public.
- [ ] Don't expect CI on the fork. Build locally for Windows (and Linux, if you can).

## Open questions

1. ~~Fan command~~ Settled: `0x03`, with the speed in all three value bytes (the bridge's form, tested on the kit).
2. ~~Rumble layout~~ Settled: `A1 7B 03 x L`. The second byte is a graded level for the left-side motor.
   The first byte alone does nothing, and with a level set it made no felt difference.
   `0x7C` behaves like `0x7B`. No right motor was found.
3. ~~Fan grading~~ Settled: graded. `40`, `80` and `FF` gave clearly faster steps.
4. ~~Hold or timeout~~ Settled: they hold. The fans and rumble ran for more than 60 s after the sender closed.
   The driver must turn them off on shutdown, and the plugin must send zeros when it stops.
5. Is upstream willing to accept hidden, momentary device-specific configuration keys, or does it
   want a generic outputs API?
