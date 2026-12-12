# Setup wizard and real-size presets (plan)

Status (7 December 2026, branch `feature/setup-wizard`):

- **Stage 1a built:** the wizard opens Room, Where you sit,
  Screens, Devices and Finish pages. It writes the room size, moves or
  adds your seat point, and updates or adds a display plane per screen (matched by capture),
  all put in the 3D scene. Screen sizes come from the OS (`QScreen::physicalSize`, EDID on
  every OS). An empty layout offers the wizard once (`setup_wizard_offered`).
- **Live 3D view built:** **Wizard...** starts from the room as it is; a new room's wizard
  starts fresh (default room, nothing placed). A small 3D view beside the pages builds up one step at a
  time: the room first, then you, screens, devices and strips, each as you reach its page.
  It works on copies; nothing in the scene changes until Finish.
- **Wizard button (12 December 2026):** **Wizard...** by the room picker; on a room that is already
  set up it asks before running again. Also reached from **+** (new room), a device card's
  measure button, or the empty-layout offer.
- **Welcome (12 December 2026):** the empty-layout offer is a welcome ("Set up my room" /
  "Skip for now") that says what to have handy. **Wizard...** has its own line under the room picker.
- **New room window built:** **+** by the room picker asks how to start: the setup wizard (fresh;
  the room is only made when Finish is pressed), copy a layout (which room, when
  there is more than one, and which parts: room size, reference points, screens, devices and
  zones, props; shared reference points are kept and renumbered), or by hand (a plain 3 x 3 m
  room). The name is asked on the second page.
- **Stage 1b, first part built:** the Devices page places OpenRGB devices as a **Point** (every
  LED in one spot) or a **Grid** (OpenRGB's matrix map spread over a measured width x height;
  keyboards default to the 19.05 mm key pitch), by the centre to three walls and a facing
  (standing towards you or a wall, or lying flat). **Identify** lights one device with a slow
  rainbow drifting from its first LED towards its last (smooth, no blinking), the rest dark, and puts every colour and mode back
  afterwards; running effects pause while it is used. A device already in the scene is moved,
  not added again. **Add with wizard** (marker button on Available Controllers device cards)
  opens just this page for that device.
- **Stage 1c built:** a Strips page. Each strip is an OpenRGB linear zone: Identify shows it
  (red end = first LED), the first LED is measured to three walls, then straight runs (direction
  and length; **To the wall** takes the length from the room). Bends are found with a steady
  white LED on the dimmed strip (-10 / -1 / +1 / +10, **Corner here**; **No bend here** joins
  runs). LEDs are spread evenly along each run. Each strip is saved as its own custom controller:
  cells as big as the closest LED gap allows (at most 10 mm), the axis it spans least as the
  layer axis, turned so it lines up with the room. Not yet: the "around the room edge" quick
  pick, "measure the end instead", and "stuck to" blockers.
- **Stage 1d built (Test step):** step 6, before Finish, so nothing in the scene has changed yet.
  Left to right / Front to back / Floor to ceiling send a hard-edged rainbow band (red leading) across the room, and the
  3D view, over
  and over (about 8 s a pass, no flashing) until stopped, from the 3D preview's LED positions on
  the real devices. Each item has **Show it** (just that one, a slow rainbow first LED to last) and **Fix it** (back to its
  settings on the Devices or Strips step; **Back to Test** returns). Colours and modes are put back when the
  step is left; effects pause meanwhile. (Replaced the after-Finish Check window and its
  Turn 90° / Swap ends buttons, which gave no feedback.)
- **Next:** stage 2 (rings, boxes and their blockers, fill-in props), and the stage 1 extras
  not built yet ("around the room edge", "measure the end instead", "stuck to" blockers).

Written 6 December 2026.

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
  knows which one they are measuring: a slow rainbow running from its first LED to its last
  (it also shows which end is the start), every other device dark. Nothing blinks or flashes
  anywhere in the wizard (photosensitivity).
- **Check at the end.** A sweep shows whether the layout is right; fixes are one click.
- **Public OpenRGB API only.** Device and zone names, LED counts and matrix maps come from
  OpenRGB as it reports them.
- **Shareable data only.** Presets use the user's own measurements, published dimensions, and
  models made by contributors or under a sharing licence. No models or data taken from games,
  shop planners or manufacturer CAD without permission.

## Wizard window

The wizard is its own window (numbered steps across the top, ticked when done and clickable
once reached; one step per page, Back / Next), opened
from the Setup tab and on first run when the layout is empty. It writes the same layout the
Setup tab edits.

## Layouts and OpenRGB profiles

Today each OpenRGB profile stores a full copy of the layout next to its effects. People use
profiles mostly as lighting setups (rainbow, gaming, work) that share one room, so the room
gets set up once per profile, and fixing it in one leaves the others out of date.

Plan: split the room from the lighting.

- **Rooms** (named layouts; "Layouts" already means custom controller layouts) are saved by the
  plugin in `rooms/<name>.json` (e.g. "My room", "Gaming corner"). A room is the room size,
  devices, screens, reference points, props and zones. Built: picker in the Room setup tile
  (+ saves the scene as a new room, - deletes one); profiles store `"room"` next to the layout
  copy, `profile_version` stays 1 so older builds still load them. A profile whose room is
  gone loads its own copy. A new room starts as a copy of the scene or empty (same room size
  and grid).
- **Later idea:** rooms as the building blocks of a house map (rooms linked by position),
  e.g. for Home Assistant. Not planned.
- A profile stores **which layout it uses** (by name) plus its effects. It also keeps a copy
  of the layout as a fallback, for a profile moved to another PC or a layout that was deleted.
- **Default:** every profile uses the one layout, "My room". Users who don't know about
  profiles never see any of this; editing the room updates every lighting profile at once.
- **Advanced:** a "Layout" picker in the plugin (Setup tab) chooses the layout for the
  current profile, or makes a new one ("New layout from this one"). A gaming-room profile can
  use its own layout while the lighting profiles share "My room".
- **Old profiles** (layout copy, no name): the first one loaded becomes "My room" if no named
  layout exists yet; others load their own copy as before until the user picks a layout.
- Saved through the plugin's existing profile save and load (`OnProfileSave` /
  `OnProfileLoad`); no change to OpenRGB.

The wizard always edits the current layout and adds to it: what is already there stays,
and the steps the user goes through add or replace those parts.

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

1. **Room.** Width, depth, height, and which corner is 0,0,0. The 3D view shows the room as you type; the text says how to measure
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
6. **Test.** Sweeps left to right, front to back, floor to ceiling. Per item: show it, or go
   back and fix it.
7. **Save** as a normal layout.

An **Add with wizard** button on Available Controllers cards runs step 5 for one new device.

## Shapes

| Shape | Used for | User gives |
|---|---|---|
| Point | Mouse, bulb, headset stand | Centre |
| Line | LED strips, light bars, TV backlights | Start, then one or more straight runs (see LED strips) |
| Grid | Keyboards, matrix panels | Centre and facing; layout from OpenRGB's matrix map |
| Ring | Fans, fan rings | Centre, facing, size (120 / 140 mm or diameter) |
| Box | Device body or prop | Size and one corner or centre |

A device can be several shapes on one box: the Intel Arc A770 Limited Edition is two rings
(fans), a ring zone, a line (back strip) and a point (logo) on a 268.6 × 98.4 × 40.8 mm box.
LED counts per zone come from OpenRGB.

## LED strips

Strips are mostly custom: cut to length, any LED density, often bent round corners (a
ceiling or floor strip going round the room). The wizard never asks for LED density or
spacing; it comes out of the numbers below.

A strip is **drawn as a path through the room** on to-scale grids, like a 2D custom
controller seen from each side:

1. **Views:** tabs for the room from above (front wall at the top) and each of the four
   walls seen from inside the room. The corners are room points, so every view shows the same
   strip; a strip can run along the floor, up a wall and over the ceiling.
2. **Draw it:** click the start (first LED; Identify's rainbow drifts from the first LED towards the last), then
   each bend, then the end (last LED). A new point starts at the same depth as the last one;
   switch views to go round a corner of the room. Drag a point to move it in that view's two
   directions, right-click or Remove to drop it. Points snap to 10 mm and line up with the
   point before or after when nearly straight. Where you sit and the screens show faintly to
   trace against. Each run shows its real length.
3. **Exact mm:** choosing a point (on the drawing or its Start / Bend / End button) shows its
   three wall rows, in 1 mm steps.
4. **Check the bends, no counting:** each bend shows the LED the lengths put there. "Light its
   LED" shows it steady white on the dimmed strip; the arrows step it one LED until it sits on
   the real bend, which also corrects the spacing either side.
5. LEDs are spaced evenly between known corners (length / LEDs); spacing is never asked.

Later: an "around the room edge" quick pick.

## Multi-part devices

One OpenRGB device can be several physical things (speaker pair, light bars, a fan hub with
several fans). The wizard splits it into parts, each becoming its own custom controller placed
on its own (three-wall measuring):

1. **Guess the parts:** OpenRGB zone names ("Left ...", "Right ..."), LampArray positions that
   cluster, preset data.
2. **Confirm with light:** each guessed part lights a different steady colour (no blinking);
   "Which one is blue?" -> Left speaker / Right speaker / not one piece.
3. **If the guess is wrong or missing:** one LED lights at a time (the same steady control as
   strip corners) and the user taps which part it's in, or "new part".
4. **LEDs inside each part:** from a preset if there is one. If the only source is a sketch
   (LampArray positions, a guess), the wizard lights each LED steady and asks where its light
   comes out: front, back, top, bottom, side, or through (out both ends).
5. **Result:** one custom controller per part ("G560 Left", "G560 Right") with the LED layout
   inside it from LampArray, a preset or a shape. The Custom Controller creator stays the
   place to fix or hand-build anything unusual.

## Depth: which face

Nobody measures LED depth. Almost every LED sits on one face of its device, and the face sets
the depth:

| Face | Depth |
|---|---|
| Front (e.g. GPU fan side, keyboard top) | 0 |
| Back (e.g. GPU backplate) | the device's thickness |
| Edge (e.g. GPU logo on the top edge) | half the thickness |
| Through (LED in a tunnel or channel open at both ends) | inside the box; the blocker box gets an open channel so light leaves at both ends |

Each shape in a preset or in the wizard says which face it is on ("Which side is it on?"),
and the layers follow from the device's thickness. Example, Intel Arc A770 Limited Edition
(40.8 mm thick): fans and ring on the front, logo on the edge (about 20 mm), back strip on the
backplate (about 41 mm).

## Blockers (which way light goes)

Blockers are the solid parts that stop light: custom controller blocker cells and Blocker
scene props. The wizard makes them from what it already knows, so there is no blocker step
and no "LED faces this way" setting:

| Thing | Blocker made |
|---|---|
| Device with a box (preset `size_mm`, or the user typed a size) | The box becomes blocker cells; its LEDs sit on the face the shape says (front, back, edge), so light can't go back through the device. Works the same for a GPU, a speaker or a case. |
| Keyboard, matrix panel | A thin box under the grid; light goes up and out. |
| LED strip | "Stuck to": wall, ceiling, floor, desk edge, back of monitor, or nothing. Walls, ceiling and floor are already the room's edges; a desk or monitor is the prop or display plane it's on. A free-hanging strip gets no blocker. |
| Furniture fill-in props | Blocker props by default. |

A box is close enough: a few mm or a rounded corner don't change how a room looks. Odd
shapes (a curved speaker, a GPU's cut-outs) are for the Custom Controller grid editor, where
blocker cells can still be painted by hand.

## Size sources

| Part | Source |
|---|---|
| Screens | The monitor's own size report (EDID, picture area in mm) pre-fills the plane; display spec sites for bezels and outside size |
| Inside the PC | Standards: ATX 305 × 244, Micro-ATX 244 × 244, Mini-ITX 170 × 170 mm with fixed standoff holes; expansion slots 20.32 mm apart from a fixed first slot; fan holes 105 mm (120 mm fan) and 124.5 mm (140 mm fan); DIMM 133.35 mm |
| Case | Manufacturer spec page: outside size and fan mounts |
| GPU, keyboards, strips | Device presets: spec page for the box, LED positions from a scaled straight-on photo or a ruler |
| Furniture | Product pages (IKEA and most shops list width, depth, height) |
| Room | Tape measure |

Databases checked (December 2026). Only RGB.NET / Artemis layouts have LED positions in mm;
everything else gives outside sizes, so LED spots otherwise come from a photo or a ruler.

- **Artemis layouts** (github.com/Artemis-RGB/Artemis.Plugins, `src/Devices/*/Layouts`, about
  165 XML files; RGB.NET format): device width and height in mm and every LED's X / Y in mm.
  Corsair fans (SP-PRO, LL, ML), Logitech keyboards and mice, some Razer, Asus, Crucial.
  Licence PolyForm Noncommercial: read them as a reference and credit them; ask the Artemis
  team before converting them into shipped presets.
- **QMK `info.json`** (GPL-2.0, same family as the plugin): key positions in key units
  (1 u = 19.05 mm) for thousands of mostly custom keyboards.
- **VIA keyboard definitions** (github.com/the-via/keyboards, GPL-3.0): KLE layouts for
  thousands of keyboards, same use as QMK.
- **Noctua 3D CAD** (noctua.at/en/3d-cad-models): official STEP models of every Noctua fan
  (exact sizes; check the terms before shipping meshes made from them).
- **Fill-in props:** no free IKEA size dataset (the Hugging Face IKEA set is non-commercial,
  the rest are paid scrapers); product pages typed in by the user stay the route.
- **Cases:** no open dataset with fan mounts; BuildCores OpenDB has outside sizes, spec pages
  have the mounts.
- **SignalRGB components:** LED positions on a small pixel grid, not mm; licence to check.
- **EloShapes** (1,400+ mice) and **RTINGS**: mouse length, width, height.
- **TechPowerUp GPU database**, **displayspecifications.com**: card length and slots; screen
  and outside sizes.

- **BuildCores OpenDB** (github.com/buildcores/buildcores-open-db): tens of thousands of
  parts in JSON, with outside sizes for speakers, desks, GPUs (length, slots, fan size) and
  more. Licence CC BY-NC-SA 4.0: use it to find a size and credit it in the preset's
  `source`; don't copy the database into the plugin.
- **BuildCores 3D models / API:** sign-up only; terms forbid reusing models or data.
- **pc-anatomy** (MIT): original, generic 3D models of PC parts, only a few real cards. A good
  example of recording sources, not a device library.
- **Games (e.g. PC Building Simulator):** not used, as in Principles.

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

## Preset library at scale

Thousands of hand-made presets is not realistic. Most devices can be covered without one,
in this order:

1. **Generic starting shapes, made at run time.** OpenRGB gives only device type, zone names,
   LED counts, zone type (single / linear / matrix) and, mostly for keyboards, matrix maps:
   nothing in mm, and matrix maps are not always right. So generic is only a first guess the
   wizard then corrects with the user:
   - Works fairly well: strips (a line, user gives runs), RAM sticks (a line on a 133.35 mm
     stick), fans when the user picks 120 / 140 mm (zone LEDs spread round a ring).
   - Rough: keyboards from the matrix map (19.05 mm key pitch) until a QMK / VIA / Artemis
     layout replaces it; mice and mousepads as a box with the LEDs spread out.
   - Not good enough: GPUs, motherboards, coolers, AIO pumps, cases, speakers. A zone is only
     a list of LEDs, so the shape is unknown; these need a preset or the wizard's shapes
     (ring, line, point on a box) with Identify to place each zone.
2. **Bulk conversion** from licence-compatible sources by script: QMK `info.json` keyboards
   (GPL-2.0); Artemis / RGB.NET layouts if the Artemis team agrees (about 165 devices).
3. **Hand-made presets for popular devices** where generic is clearly wrong (unusual shapes:
   GPUs, speakers, cases, AIO pumps), sizes from spec pages / OpenDB, LEDs from photos.
4. **Community submissions:** the existing Custom Controller export, a "measure your device"
   guide, and a list of OpenRGB-supported devices with no preset yet so people can pick one.
5. **Devices that report their own layout:** HID LampArray (Windows Dynamic Lighting) devices
   report size and each LED's 3D position (micrometres). OpenRGB's HIDLampArrayController
   already reads both, but squashes the positions into a matrix map, losing mm and depth.
   Suggest upstream that RGBController carries the real positions and box; any device that
   reports them then needs no preset. Caution: positions are what the maker chose to report.
   The Logitech G560 (read through Windows' LampArray API, December 2026) reports both
   speakers as one 166 × 148 × 180 mm box with 4 lamps, two per side about 85 mm apart:
   a sketch, not where the two speakers stand. Multi-part devices still need the wizard.

   **Until then (Windows):** read the layout through Windows' LampArray API
   (`Windows.Devices.Lights.LampArray`: `BoundingBox`, `GetLampInfo(i).Position`, kind,
   purposes). Windows reads the layout from the device when it's plugged in and keeps it, so
   this sends nothing to the device; OpenRGB keeps controlling the colours, and we never set a
   colour (so Dynamic Lighting doesn't take the device). Match to the OpenRGB controller by
   USB VID / PID in the device ID and OpenRGB's location string. Used by the wizard and the
   Custom Controller dialog as "Import layout from device", as a starting preset the user can
   correct. Built: **Find layout** button in Object Creator > Layouts (saves a device's info
   to send in, on every OS; **Build layout** there for native LampArray only; see
   `lamparray-data.md`)
   (`LampArrayLayouts.cpp`, `OpenRGB3DSpatialTab_LampArray.cpp`); lamp i -> OpenRGB LED i,
   cells 10 / 5 / 2 / 1 mm (largest that keeps lamps apart), layers front to back. Linux / macOS have no such API (only raw HID, which could collide with OpenRGB),
   so there it's the wizard only.

## Linked LEDs

One OpenRGB LED can drive several physical lights (12 V strips with one chip per 3 LEDs, fans
with several LEDs on one channel, the G560's front and back light). A linked LED is one
OpenRGB LED placed at several spots:

- The custom controller (and the wizard: "this LED also lights here") allows the same LED in
  more than one cell.
- Effects sample every spot where it really is; the LED gets the average colour, so a wave
  shows as it passes either end, not only at the middle.
- The 3D view draws every spot in the LED's colour; each spot has its own light path for
  blockers.

**Light strength:** nothing reports lumens (LampArray only gives colour steps: the G560 says
255 levels per colour, no gain). Presets get an optional strength (small LED, light bar, wall
washer) so room effects can weigh a big wall washer above a keyboard key; the user can change
it in the wizard. Off by default: every light counts the same until the user turns light
strength on (one switch), so nobody has to set it.

### Example: Logitech G560

Per speaker (spec 166 × 148 × 118 mm; LampArray reports 4 lamps, 2 per speaker): the LEDs
sit in a channel along the bottom that runs front to back. Most light leaves through the big
round opening at the back (wall washer), some under the front grille. Preset: box as a
blocker with an open bottom channel front to back, each speaker's light one linked LED at two spots, the front and
back ends of the bottom channel (the two physical LEDs share one colour).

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

0. **Named layouts** shared by OpenRGB profiles (see Layouts and OpenRGB profiles). Built
   first: the wizard needs one layout to write to.
1. **Wizard core:** room, seat, screens (with EDID pre-fill), point / line / grid devices,
   check sweep, Add with wizard.
2. **Rings, boxes (with their blockers) and fill-in props.**
3. **Preset format with real mm** (fields above), suggestions by device name, a few common
   cases, keyboards and GPUs to prove it.
4. **PC case wizard.**
5. **Library growth:** a "measure your device and send it in" guide in the presets repo, the
   existing Custom Controller export as the way to contribute, meshes as they arrive.

## Next up (agreed 2026-12-11)

1. **Devices keep their layouts.**
   - Shape "Its own layout" is the default: OpenRGB's zones laid out by their type (matrix
     map, linear line, single point).
   - A device already in the layout keeps its LEDs and is only moved and turned.
   - Point is only for one-spot things (bulb, mouse).
   - Devices whose LEDs sit in a custom controller show as "in custom controller X" with
     nothing to tick; the custom controller gets its own card (move and turn, layout kept).
   - LED strip devices (OpenRGB device type LED strip) and linear zones go to the Strips
     page, not the Devices page.
2. **How-to pages and a Wizard settings tab.**
   - Before Room, Where you sit, Screens, Devices and Strips: a short how-to page with a
     simple, slow drawing (dotted line drawing itself wall to wall, a face with dotted lines
     to the walls and floor, a monitor with its turn arc, a strip drawn corner by corner)
     and a worked example with real numbers (for example a 3600 x 4000 mm bedroom with a
     2400 mm ceiling). Part of the same step on the step bar. Nothing blinks or flashes.
   - The Room how-to also lists what you need: a long tape, a laser measure (optional),
     a phone measuring app for rough distances, a helper.
   - A Wizard tab in the Setup tab's settings: how-to pages on or off (each how-to page
     also has "Don't show these again"), and units (mm, cm or inches).
   - Built 2026-12-12: the how-to page shows the first time each step is reached going
     forward (Next goes on to the step's page; Back on a step's page shows its how-to again).
     The Room drawing is a computer desk: you sit right up to it, the monitor above your head. Each has a slow drawing, plain steps and an
     example in the chosen units. Settings keys `setup_wizard_howto` (bool) and
     `setup_wizard_units` (0 mm, 1 cm, 2 inches). Length boxes still hold mm and step 1 mm;
     only what they show and take changes.
   - Device facings are all fixed to the room (back, front, left, right wall; flat up with
     its top edge towards the front wall; flat down; as it is now). Nothing turns towards
     where you sit any more, so moving a device with the sliders never turns it.
   - Devices list (2026-12-12): the Devices step lists every device as a card (name, LEDs,
     Identify, + / -), about five tall, scrolling. Clicking a card picks it; only the picked
     device's settings show, below the list, and only once + has placed it. Its wall sliders stop
     half its size (as turned) short of each wall, so it can't be put through one. Identify on a
     custom controller runs the slow rainbow over its LEDs, whichever devices they are on. Placed cards are
     tinted with the system highlight colour, the picked one framed in it. The list sits in a
     "Your devices" card (how many are placed); a "Settings" divider line splits it from the settings card below. "Add the next piece"
     and what is placed so far sit at the top of the settings. Test's **Fix it** picks the
     device and the Next button reads **Back to Test**.
   - Pictures and turn (2026-12-12): each how-to step's caption sits on the picture in a
     numbered card over the floor (centred, as wide as its text, so tapes stay in view); the
     summary text moved under the picture. Screens and devices share one front-wall room (desk
     strip, monitor, speaker, plant, shelf in the same places), and every view from above is the
     same card (front wall on top, desk, keyboard, you). Turn: measure the screen's left and right
     ends to the front wall and sin(turn) = (left - right) / width; a typed turn or Face me fills in
     the two distances to set the screen to match.
   - Strip grid (2026-12-12): each wall has its own colour (edge stripe, label, view tab dot) and
     its axis and value (left wall · X = 0); Snap to grid (on by default) puts points on the grid.
   - Settings under the row (2026-12-12): on the Devices and Screens steps each row's settings
     open right under it instead of below the whole list. + opens them, − closes them unless the
     user opened them by hand; the arrow at the end of the row (or clicking the row) opens or
     closes them by hand and they stay that way. The list no longer scrolls on its own.
   - Back to Finish (2026-12-12): Edit on the Finish page sets Next to Back to Finish, like Fix it
     and Back to Test.
   - Limits note (2026-12-12): the welcome, the Devices bullets, the Strips tick box tooltip and
     the Finish page say the wizard does the basic layout; fans, GPUs and LEDs in layers or 3D
     shapes go in as a simple shape and are better built in the custom controller editor.
     The Test step has a card for it ("A device still looks a bit off?"): it's expected, and the
     editor is an advanced tool, best tried after the basic setup.
   - Which zones are strips (2026-12-12): the Strips step lists only line-shaped zones that look
     like strips or light bars: an LED strip or light device, a zone whose length can be set (an
     addressable header), or a name with strip / bar / underglow / ARGB / header / channel / edge
     (not fan, ring, logo, pump, DIMM, key, mouse). "My strip isn't listed" shows every other
     line-shaped zone, so an oddly named strip is never lost; a zone already drawn always stays.
   - Strips, Test and Finish rework (2026-12-12): a tester kept adding bends by clicking the
     drawing and gave up. Clicking now only moves the chosen point (or drags it); bends come from
     **Add a bend** (halfway between the last point and the end, LED halfway too). The points are
     a row of buttons (Start, Bend n, End); a "Now:" line says what to do for the chosen one, and
     choosing a point lights its LED on the real strip. The chosen point's section ("Bend 1: where
     is it?") has its distances, ◀ LED ▶ for bends, Remove this bend and Next point.
     Test: three big direction buttons with a line saying what is happening; each item is a tile
     (name, Device / LED strip and LED count, Show it, Fix it). Finish: a title, a count line,
     then a card per step (Room, Screens, Devices, LED strips) with tiles and an Edit button; a
     strip without a name shows its zone's name.
   - Devices how-to (2026-12-12): testers clicked their real keyboard and mouse to identify
     them. The drawing now opens on a list card with its Identify button pressed (the device
     lights up), then X, Y and a from-above Z measure from the device's middle. Parts are
     "pieces": "All in one place?" / "Put in the room: All of it in one spot (most devices),
     Just one zone of it (like the left speaker), Just one LED of it" and "Add the next piece".
   - Axes and screens (2026-12-12): room sizes read Width (X), Depth (Z), Height (Y) with a
     plain line each (how wide / long / tall); wall pickers read "left wall (X)" etc. Screens
     start not added (the user presses +), unless the room already has that screen.
   - Clearer wording (2026-12-12): each wall row reads "Distance to [left wall]" (a distance
     to one wall, not a size across the room). Screens and devices say under Where it is that
     it is from the middle, not the edges; "picture" is now "screen" / "lit area". The Screens
     how-to has a from-above phase for the front-wall distance, and says Turn is only for a
     screen angled towards you.
   - Reminders and units (2026-12-12): each step's page starts with a short "What to do"
     bullet list. A "Measure in" picker (mm, cm, inches) sits by the Back / Next buttons from
     the start; changing it redraws every length box and text at once, and the choice is
     saved to `setup_wizard_units` for next time (the Wizard settings page shows it too).
   - Screens list (2026-12-12): the Screens step works the same way: a "Your screens" card
     (+ adds a screen, - takes it out), the "Settings" divider, and only the picked screen's
     Picture and Where it is below, once added.
   - Devices in parts (2026-12-12): each device's settings have "What to place" (the whole device,
     one zone or one LED, the scene's granularity 0 / 1 / 2) and "Add the next piece", so a
     speaker pair can be placed as its left and right zones, each with its own position and
     facing. The card says what is placed and what is left; zones and LEDs another part
     already covers can't be picked again, and the whole device can't share a card with
     parts. Zones and LEDs already in the scene come back as parts. A device placed whole
     must be removed in the Setup tab before it can be split.
     LEDs a custom controller in the scene already holds can't be taken by a part; only a
     device whose LEDs are all held is skipped ("place that custom controller instead").
3. **Strips in 3D with view tabs.** Built 2026-12-11:
   - Corners are room points; tabs From above, Front, Back, Left, Right wall. Clicking adds a
     corner at the last corner's depth; dragging moves it in that view's two axes (snaps to
     10 mm). Floor to wall to ceiling in one strip. Run lengths sit on the drawing.
   - Point rows: Start / Bend n / End (click to choose), its LED, arrows for a bend. The
     chosen point has wall rows to the exact mm and "Light its LED".
   - Reopening (built 2026-12-11): the drawing is saved in the strip's custom controller file
     ("wizard_path": room name and corners in room mm, left out of portable presets). The
     Strips page reopens the strips drawn in this room, and Finish swaps that controller in
     place (same scene entry) instead of making a second one. Editing it in the Custom
     Controller creator drops the drawing, so the wizard then treats it as an ordinary custom
     controller. Reverse LEDs reverses the saved drawing too. Removing a reopened strip only
     takes it off the page; the controller stays.

## Later: measuring tools

Ideas for after the wizard works. None of these is planned for a stage yet.

- **Typed units (do first).** The mm boxes accept `3.215 m`, `321.5 cm` or `3215`. Then any
  Bluetooth laser meter in keyboard mode (for example the Leica DISTO range) types readings
  straight into the box that has focus, with no Bluetooth code in the plugin.
- **Direct laser Bluetooth (probably not).** OpenRGB does not ship Qt Bluetooth, so this means
  bundling it or writing separate Windows, Linux and Mac code, plus one protocol per brand.
  Only worth it for a meter that has no keyboard mode.
- **Phone remote.** The wizard shows a QR code that opens a small page served by the plugin on
  the home network, with a pairing code, so numbers can be entered while standing at the spot.
- **Room scan (iPhone only).** Apple RoomPlan gives walls, doors, windows and big objects (TV,
  table and so on) as boxes with size, position and facing. Import that for the room size,
  the screen and the desk. It does not find PC cases, fans or LED strips.
- **LED mapping by camera.** The plugin lights one LED at a time through the OpenRGB SDK, in
  a steady colour with no blinking or coded flash patterns, and a camera finds each dot.
  - First step: a webcam or one phone photo gives a flat map, which is enough for a case
    panel or a desk strip.
  - Later: a phone app with AR tracking (ARKit on iPhone, ARCore on Android) knows where the
    phone is in every frame, so walking around gives each LED's 3D position. This is the way
    to map PC cases.
  - Needs a native phone app; a web page cannot use RoomPlan, and on iPhone it cannot use AR
    tracking. Hidden or reflected LEDs get fixed by hand afterwards.

## Decided

- The wizard is its own window.
- Preset shapes convert to the custom controller grid on load (few mm accuracy is enough).
- LED depth comes from the face a shape is on, not from measuring.
- The wizard is built on its own branch and merged when it works.
- The wizard adds to the current layout; it never starts a new one by itself.
- Blockers come from the device box and the face its LEDs are on; strips from what they are
  stuck to. No separate blocker step.
- Identify is a slow rainbow on the chosen device or zone with everything else dark; no
  blinking anywhere in the wizard.
- Strips are drawn as a path on one flat surface; bends are checked by moving a lit LED, not
  by counting, and spacing is worked out, never asked.
- Profiles share named layouts; "My room" is the default for every profile.
- Positions are measured as distances to three walls (one per axis, any wall), from the
  object's facing edge when its size is known, else from its centre.
