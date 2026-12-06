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

## Wizard window

The wizard is its own window (steps down the side, one step per page, Back / Next), opened
from the Setup tab and on first run when the layout is empty. It writes the same layout the
Setup tab edits.

## Placing things: distance to three walls

Any object or device is placed by three distances, one per axis, each to whichever wall is
easiest to reach (a laser measure works well):

| Axis | Measure to |
|---|---|
| Side to side | the left wall or the right wall |
| Front to back | the front wall or the back wall |
| Up and down | the floor or the ceiling |

What the distance is measured from depends on whether the object's size is known:

- **Size known** (preset, or the user typed width / depth / height): measure from the edge
  facing that wall. Example: a desk with its left side and back nearly against walls ->
  right edge to the right wall, front edge to the back wall, top to the ceiling.
- **Size not known:** find the centre of the object and measure from there.

Defaults so a beginner never has to choose: the wizard suggests the nearest wall on each axis
(one click switches to the opposite wall), height is measured from the floor unless the user
picks the ceiling, and the edge is chosen for them (the edge facing the chosen wall, or the
centre when the size is unknown).

The wizard shows a top view and a side view with the chosen wall and edge highlighted, then
works out the position. Rotation is picked separately (facing: towards the front wall, a side
wall, etc., or a turn in degrees). The room itself is measured wall to wall once (step 1).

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

## Depth: which face

Nobody measures LED depth. Almost every LED sits on one face of its device, and the face sets
the depth:

| Face | Depth |
|---|---|
| Front (e.g. GPU fan side, keyboard top) | 0 |
| Back (e.g. GPU backplate) | the device's thickness |
| Edge (e.g. GPU logo on the top edge) | half the thickness |

Each shape in a preset or in the wizard says which face it is on ("Which side is it on?"),
and the layers follow from the device's thickness. Example, Intel Arc A770 Limited Edition
(40.8 mm thick): fans and ring on the front, logo on the edge (about 20 mm), back strip on the
backplate (about 41 mm).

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
- `shapes`: list of shapes in mm from the box's corner, each with its face (front, back, edge)
  and linked to an OpenRGB zone name (and LED range if a zone covers more than one shape).
- `match`: OpenRGB device names this preset fits, for suggestions.
- `source`: where the sizes came from (spec page link, "measured", photo-scaled).

Old presets without these load as they do now. On load, shapes are converted to the custom
controller grid like any other preset: a few mm out still works fine. Each preset picks a cell
size small enough for its tightest spot (e.g. 5 mm for a dense fan ring, 10 mm for most
things); if two LEDs land in the same cell, the second moves to the nearest free one. The mm
values stay in the preset so it can be re-made finer later. Where zone names differ between devices, the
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

## Decided

- The wizard is its own window.
- Preset shapes convert to the custom controller grid on load (few mm accuracy is enough).
- LED depth comes from the face a shape is on, not from measuring.
- The wizard is built on its own branch and merged when it works.
- Positions are measured as distances to three walls (one per axis, any wall), from the
  object's facing edge when its size is known, else from its centre.
