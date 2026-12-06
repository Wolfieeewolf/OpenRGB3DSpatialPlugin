# Setup wizard and real-size presets (plan)

Status: plan, nothing built yet. Written 6 December 2026.

## Goal

A beginner should get a correct 3D layout without placing anything by hand: measure a few
points, pick devices from a list, and the plugin places every LED in real millimetres. The
Setup tab stays as the advanced route; the wizard only does the first pass and everything it
makes stays editable.

## Principles

- **Real sizes first.** Every size comes from a published source where one exists (standards,
  spec pages, the monitor itself), from a preset, or from the user's tape measure. Never guess.
- **Few numbers per thing.** Devices are built from a handful of shapes, so most need two or
  three measurements.
- **Identify before measuring.** The wizard lights the device or zone (Identify) so the user
  knows which one they are measuring.
- **Check at the end.** A sweep shows whether the layout is right; fixes are one click.
- **Public OpenRGB API only.** Device and zone names, LED counts and matrix maps come from
  OpenRGB as it reports them.
- **Shareable data only.** Presets use the user's own measurements, published dimensions, and
  models made by contributors or under a sharing licence. No models or data taken from games,
  shop planners or manufacturer CAD without permission.

## Wizard steps

1. **Room.** Width, depth, height, and which corner is 0,0,0. A picture shows how to measure
   (tape from that corner, along the floor, up the wall).
2. **Where you sit.** Head position, saved as a reference point. Placement, ambilight and
   facing effects use it.
3. **Screens.** Pick the monitor; its size is pre-filled (see Size sources), the user measures
   the screen centre. Creates the display plane and links screen capture.
4. **Furniture (optional).** Desk, shelves, chair as fill-in props (see Fill-in props).
5. **Devices**, one at a time:
   - Suggest a matching preset from the OpenRGB device name; the user confirms or picks
     another.
   - With a preset: measure one point and pick which way it faces.
   - Without one: pick a shape (below) and measure it.
6. **Check.** Sweeps left to right, front to back, bottom to top. Per device: reverse strip,
   turn 90°, swap ends, or go back and re-measure.
7. **Save** as a normal layout.

An **Add with wizard** button on Available Controllers cards runs step 5 for one new device.

## Shapes

| Shape | Used for | User gives |
|---|---|---|
| Point | Mouse, bulb, headset stand | Centre |
| Line | LED strips, light bars, TV backlights | First LED and last LED; LEDs spaced evenly between |
| Grid | Keyboards, matrix panels | Centre and facing; layout from OpenRGB's matrix map |
| Ring | Fans, fan rings | Centre, facing, size (120 / 140 mm or diameter) |
| Box | Device body or prop | Size and one corner or centre |

A device can be several shapes on one box: the Intel Arc A770 Limited Edition is two rings
(fans), a ring zone, a line (back strip) and a point (logo) on a 268.6 × 98.4 × 40.8 mm box.
LED counts per zone come from OpenRGB.

## Size sources

| Part | Source |
|---|---|
| Screens | The monitor's own size report (EDID, picture area in mm) pre-fills the plane; display spec sites for bezels and outside size |
| Inside the PC | Standards: ATX 305 × 244, Micro-ATX 244 × 244, Mini-ITX 170 × 170 mm with fixed standoff holes; expansion slots 20.32 mm apart from a fixed first slot; fan holes 105 mm (120 mm fan) and 124.5 mm (140 mm fan); DIMM 133.35 mm |
| Case | Manufacturer spec page: outside size and fan mounts |
| GPU, keyboards, strips | Device presets: spec page for the box, LED positions from a scaled straight-on photo or a ruler |
| Furniture | Product pages (IKEA and most shops list width, depth, height) |
| Room | Tape measure |

Not in the library: the wizard says "look up the size on the product page" and takes the
numbers.

## Preset format (additions)

Existing custom controller presets keep their fields (category, brand, model, OpenRGB device
names). New, optional fields:

- `size_mm`: outside box (width, height, depth).
- `front` and `up`: directions, so facing means the same in every preset.
- `shapes`: list of shapes in mm from the box's corner, each linked to an OpenRGB zone name
  (and LED range if a zone covers more than one shape).
- `match`: OpenRGB device names this preset fits, for suggestions.
- `source`: where the sizes came from (spec page link, "measured", photo-scaled).

Old presets without these load as they do now. Where zone names differ between devices, the
wizard falls back to Identify and asks.

## Fill-in props

Scene props built from a few numbers until real meshes exist:

- **Desk:** width, depth, height; top of fixed thickness plus four legs.
- **Shelf or cabinet:** box with evenly spaced shelves.
- **Chair, sofa, bed:** seat box and back box.
- **Monitor stand or arm:** thin post under the display plane.

Props are saved by size, so a contributed mesh can replace a fill-in prop in place later.

## PC case wizard

1. Board size (ATX / Micro-ATX / Mini-ITX) and case: preset, or outside size and fan mounts
   from the spec page.
2. Fans: how many and where (front, top, rear, bottom), size each.
3. GPU: preset or box; which slot.
4. RAM sticks, motherboard strip, other strips.
5. Match each OpenRGB zone to a part, using Identify.
6. Builds a custom controller from shapes, placed in real mm by the ATX and fan numbers; no grid
   painting. The Custom Controller grid editor stays for anything unusual.

## Stages

1. **Wizard core:** room, seat, screens (with EDID pre-fill), point / line / grid devices,
   check sweep, Add with wizard.
2. **Rings, boxes and fill-in props.**
3. **Preset format with real mm** (fields above), suggestions by device name, a few common
   cases, keyboards and GPUs to prove it.
4. **PC case wizard.**
5. **Library growth:** a "measure your device and send it in" guide in the presets repo, the
   existing Custom Controller export as the way to contribute, meshes as they arrive.

## Open questions

- Where the wizard lives: its own window, or a card in the Setup panel using the inline editor.
- Coordinates the user measures in: room corner only, or also "from the desk edge" with the
  desk as a sub-origin.
- How a preset's `shapes` map to the existing custom controller grid (convert to cells on
  load, or keep mm positions alongside).
