# HID LampArray: what devices report, and what reaches plugins

HID LampArray is a USB HID standard (HID Usage Tables, Lighting and Illumination page 0x59).
Keyboards, mice, speakers, headsets, cases, light bulbs, furniture, art pieces and more can
use it. The device describes itself: its size, and where each lamp sits in 3D.

## Rule: every OS or nothing

The plugin must work the same on Windows, Linux and macOS. OpenRGB owns the device on every
OS, and the plugin only uses OpenRGB's public API. So the **only** cross-platform source for
this data is OpenRGB passing it on.

The Windows reader (`shared/controllers/LampArrayLayouts.cpp`, through Windows Dynamic
Lighting) is a **research tool and stopgap**:

- It never sends anything to the device. Windows read the layout when the device was plugged
  in.
- **From device** saves a full report per device to `<plugin settings>/lamparray/<name>_<vid>_<pid>.json`.
  Each report has three parts:
  - `hid`: what the HID standard gives. This is the same on every OS.
  - `windows_only`: what Windows adds on top.
  - `openrgb`: what plugins get from OpenRGB today.
- Layouts it makes are plain custom-controller JSON. They export and import on any OS.

No feature may depend on the Windows reader alone. A feature built on LampArray data waits
for OpenRGB to pass that data on, or it reads the data from a saved layout or preset.

## Native vs virtual LampArray devices

Some devices don't speak LampArray themselves. The maker's Windows driver shows a **virtual**
LampArray device instead (its Windows ID contains `HID_DEVICE_SYSTEM_VHF`). Example: the
Logitech G560, which OpenRGB drives through its Logitech HID++ driver, not through
HIDLampArray.

- For a **native** device, the layout comes from the device itself, so OpenRGB can pass it on
  on every OS (the ask below).
- For a **virtual** device, the layout only exists on Windows. The cross-platform route is a
  **preset**: make the layout once on Windows with From device, check it, and ship it as
  custom-controller JSON.

## Field by field

"OpenRGB reads" is `HIDLampArrayController`. "Plugins get" is what `RGBController_HIDLampArray`
puts in the RGBController.

### Device

| HID field | What it is | OpenRGB reads | Plugins get |
|---|---|---|---|
| LampCount | number of lamps | yes | yes (LED count) |
| BoundingBox W/H/D (µm) | real device size | yes | **no** |
| LampArrayKind | keyboard, mouse, speaker, chassis, furniture, art, ... | yes | partly: mapped to a device type; peripheral, scene, notification, chassis, wearable, furniture and art all become "accessory" |
| MinUpdateIntervalInMicroseconds | fastest safe update rate | yes | **no** |
| Vendor / product ID, version | identity | VID/PID through hidapi | in the location string only |

### Per lamp

| HID field | What it is | OpenRGB reads | Plugins get |
|---|---|---|---|
| Position X, Y (µm) | lamp position on the front | yes | **no**: rounded into a matrix row and column; the real spacing is lost |
| Position Z (µm) | depth (front or back of the device) | yes | **no** |
| LampPurposes | control (key), accent, branding, status, illumination, presentation | yes | **no** |
| Red/Green/Blue/Intensity level counts | colour depth; 1 level means on or off only | yes | **no** |
| IsProgrammable | false means a fixed-colour lamp | yes | **no** |
| UpdateLatencyInMicroseconds | delay before the lamp shows a colour | yes | **no** |
| LampKey (HID keyboard usage) | which key the lamp sits under | yes | as the LED name only |

### Windows only (not part of the device data, so nothing to ask for)

- Dynamic Lighting on/off
- Dynamic Lighting brightness
- Whether the device is connected
- Virtual-key codes (Windows' own names for keys; the HID LampKey above is the cross-platform form)

## The OpenRGB ask

Everything marked **no** above. OpenRGB already reads all of it, so the ask is to pass it on.
For example:

- **Device:** a size in mm.
- **Each LED:** an optional 3D position in mm, a purpose, level counts (or a programmable
  flag) and a latency.

Then every OS gets real layouts, and the plugin's From device works on Linux and macOS with no
Windows code.

To build the case, run From device on as many LampArray devices as possible and keep the
reports. Each report shows, side by side, what the device says and what OpenRGB passes on.
