# Changelog

## Unreleased

### Faster 3D view and effects
- The 3D view and all effects draw with Direct3D on Windows, Metal on macOS and Vulkan on Linux. OpenGL
  is gone: a Linux computer needs a Vulkan driver.
- The colour of every light now comes from the graphics card: Volume, Audio, Media, Shader Field, Reactive,
  Screen Mirror, Minecraft, Game wrapper capture, Movie Sync, action shows, and the receivers of
  Emitter + relay. Rooms with thousands of lights and shows with many layers cost much less.
- The room grid and the lights are drawn by the same code, so the grid shows what the lights do.
- All layers and actions of a frame go to the graphics card together, so big effect stacks cost
  much less.
- An effect's first start no longer holds up OpenRGB while its shader compiles: it lights up a moment
  later. After that the shader is kept on disk.
- Rich colours fade out softly: a faint glow used to stay grey at a third of full brightness and then went
  black at once. Scrolling colours no longer jump when they start over.
- Surface Ambient presets (Fire, Water, Lava...) make their colours on the graphics card, so the room grid shows
  the same colours as the LEDs. Before, it showed them in the colours of the colour list. Needs the new
  `surface-ambient.fs` from the presets.
- Effects with many moving things can work each one out once a frame (`particleMain`), which costs the
  graphics card much less.
- Bubbles and Particle Field look the same on every computer, whichever graphics API
  it uses. Compared with before they fall in other places.
- Media effects are new: **Picture Room** puts your picture or GIF round the walls, on one side, over you as a sky, or
  only its colours in the room; **Picture Shapes** turns it into a lantern, a tunnel, sailing pictures or growing
  shapes. They replace Texture projection and Omni shape texture, and need the new presets.
- Reactive is three new effects. **Press Pulse** is the one you know: one clean ring, filled wave, shock or tap from
  every key, in many shapes. **Press Waves**: every key and button sends ripples that bounce off your walls, blasts, or
  walls of light. **Press Glow**: what you press glows while you hold it, spreads like ink, or throws sparks that
  bounce on the floor. They need the new presets and replace the old Reactive effect; add them to your layers again.
- **Screen Mirror** is new and has five modes: **Wrap around** is the one you know, **Closest edge** is like lights stuck
  behind a TV, **Real light** lets the whole screen shine into the room, **Across your lights** spreads the picture over
  one keyboard or panel, and **Mood** is one calm colour. **Highlights only** turns the background off, so just sabers,
  spells, fire and explosions light the room. **Less white** is stronger, and **Ignore dark** is now **Hide dim light**.
  Light can get dimmer with distance (**Fades with distance**), which did nothing before, and moving pictures no
  longer sparkle. **Wave to edge** is in each display's settings, and the 3D view shows the wave now too. Your
  displays, black bars, zones and wave carry over.
  Colours, smoothing and brightness are set once for all displays. The resolution looks after itself, and falloff
  curve, invert and edge softness are gone. It needs `effects/ambilight` from the new presets.
- **Effect fills: Whole room** works on every effect again, also on the media, reactive and audio ones.
- Effects light your room even if you never open the 3D tab.
- The room grid overlay is lighter on the graphics card, most of all with several layers and big
  dots, and uses less memory. It shows more than one Screen Mirror, Reactive or Minecraft layer at
  the same time.
- Imported models are drawn whole, however big they are, in the 3D view and in the small preview.
- What you select in the 3D view has a thicker outline, so it is easier to spot.

### Music
- **Bass Punch** is a new effect: every kick jumps up your walls, blasts out with sparks, rolls a wall of air past
  you, or cracks the floor open. Pick the side it comes from, or let the kicks take turns. Needs the new
  `bass-punch.fs` from the presets.
- The plugin listens to music in a new way: it splits the sound into **kick, snare, hi-hats, bass, vocals and
  melody**, and each effect picks the part it follows under **Listen to**. It adjusts to loud and quiet music by
  itself. A new **mixer** under Audio Input shows what each part hears, with a fader for each. It takes the place of
  Amplitude, Decay and the equalizer, and effects no longer have Low Hz and High Hz unless they show a spectrum.
  Saved audio effects start on their usual part again.
- **Audio Pulse** is a new effect: a clean ring with every beat, ripples at your lights, a wall of light that splits both
  ways, or a star of beams. Its six old beat waves are gone.
- **Note Sparkle** is a new effect: every note of the tune twinkles at your lights, lets go fireflies, floats up like a
  lantern, or circles round you. In **Chord** the notes that sound share your lights out between them.
- **Audio Solo** is new, for one part of the music on one controller: a glow, a meter, a runner for every hit, or
  sparkles. Add it once for each controller and give each its own **Listen to**.
- **Audio Sprites** is new: lights that move with the music. One glides round in lofi mode, runs along your strips and
  steps on with every beat, zips from light to light, or floats up as bubbles. **Flow** follows the tune, not the beat.
- **Audio Club**, **Audio Concert**, **Audio Party** and **Audio Chill** are new. Club has a dance floor, lasers, a
  tunnel, and a build-up that opens at the drop. Concert has a stage wash, spotlights, flame jets and a crowd with
  its lights up. Party has chasing bulbs, a mirror ball, confetti and jelly blobs. Chill is for the background and has a
  **Game mood** that follows what you play.
- **Follow music** is new on every effect that isn't made for music: pick Kick, Bass, Vocals or another part, and the
  effect hurries on and glows up with it. Choose movement, light or both, and how strong.
- **Audio Equalizer** is new and takes the place of **Spectrum Bars** and **Audio Strip Visualizer**. Bars stand all
  round your room with caps that fall slowly, hills of sound roll through it, trails run on through your lights, or
  every light simply glows with its own pitch. Choose which way the pitches run and where the bass is.
- **Audio Stage** is new: bass at your floor lights, hi-hats at the ceiling and the rest in between. It works out where
  your lights are, and you can turn it round.
- **Audio Paint Brush** lights far more of your lights, also on a desk.
- **Audio Level** has waves across the top that move with **Speed**.
- Fixed a crash that could happen when you picked another layer or effect.
- Audio devices that you connect or switch on while OpenRGB runs, such as wireless headphones, show up by themselves.
  On Windows the new **Default output** follows whatever you listen on. A device you picked is used again when it is back.
- Listening starts by itself when an audio effect runs and stops a few seconds after the last one, so **Start
  Listening** and **Stop** are gone. So are the level bar and the spectrum picture: the mixer shows what it hears.
- Audio effects have fewer settings, under **Effect**, **Music** and **Wave**. Gone are **Trigger lag**, **Fill edge**,
  **Bar edge** and **Shell edge**, and the sliders that did nothing. **Pulse colour** is now **Music picks** on the
  Colour tab.

### Movies and actions all round you
- The Action Editor has a new **Movie** section with 34 real 3D effects that fill the room round you: explosion,
  gunfire, laser bolts, fly-by, hyperspace, meteors, portal, thunder, blizzard, tornado, underwater, a big wave,
  fire, fog, police lights, heartbeat and more. Fire, rain, sparks and snow are made of thousands of particles.
- They know where your lights are, so they work on a desk as well as in a whole room, and none of them strobes.
- Each has sliders of its own under **This effect**.
- 30 new Movie Sync looks in **Action**, **Space**, **Nature** and **Mood**, and 15 new trigger actions. Needs the
  new `action-editor`, `movie-sync` and `triggers` files from the presets.
- **Plane sweep**, **Solid flash** and **Sparse spark** are gone: use **Scan beam**, **White flash** and
  **Camera flashes**.
- Clip pictures on the timeline no longer stay black when the graphics card wasn't ready for them.

### Patterns at full size
- **Patterns** is an effect of its own: pick one of the 62 patterns and it plays over your walls: fire, falling
  water, polar lights, a twister, night rockets and simple waves and stripes. Each has its own colours, or use
  yours or the rainbow. All of them have new names, height and depth, and move smoothly. Needs the new `patterns.fs` and `.kernel` files from the presets.
- **Pattern** under **Colours and patterns** uses the same full-size patterns. Before, each was squeezed into one
  line of light and stretched over the room. New layout **Around the walls**, and it follows Speed.
- **Wave** (Gradient wave), **Light Shapes** (Solid) and **Harmonic Pulse** (Multi color) have a **Layout** too, and
  **Traveling Light** (Wave Fronts) has four more front shapes: which way it runs through the room.

### Changed
- **Grid Kit** is **Neon Grid** now, with sharper lasers, a clear hologram box and new modes: Laser Grid, Falling
  Blocks and Light Runners. Its plasma orb, hyperspace and lightning are left to Plasma, Hyperspace and
  Thunderstorm. Add the effect again where you used it.
- **Space** is part of **Hyperspace** now: Black hole, Wormhole and Starry night, made new. Add Hyperspace where you
  used Space.
- **Depth Tone** is **Depth Layers** now: colour steps, shells, sheets of light, picture frames and fog, in any
  direction. Add the effect again where you used it.
- **Surface Ambient** covers the things on your desk as well as the walls, throws sparks and spray, and has Rain.
  Soft glow takes the place of the plain motions.
- **Color Wheel** has two new shapes, Corkscrew and Ball, and turns round the middle of your lights. Your own colours
  meet without a hard edge.
- **Hex Lattice, Breathing Sphere and DNA Helix** are brighter towards the edge of the effect. A fade
  you could not see or change is gone.
- **Effects tune themselves to your setup.** Volume, Audio, Media and Shader Field effects fill the space round
  your lights, whether that is one keyboard or a whole room, and follow when you move, add or remove a device.
  They look at each device too: a light far from the next one shows what happens all round it, and with few
  lights the shapes get larger and simpler. Layers you saved before do this as well. For the whole room, set
  **Effect fills** to **Whole room** under **Bounds and shape**.
- **Height bands** change the colours the way their settings say, for every effect, Reactive too.
- **Audio** effects colour the lights as they colour the grid, and **Music picks** (was **Pulse colour**) works in all of them.
- **Emitter + relay:** devices cast softer shadows, and the room's walls count when you switch
  on **Walls count too** (this switch did nothing before).
- **Minecraft Room Ambilight:** the room grid shows the game all around you. It used to guess from the lights
  you have, so places without lights showed the wrong part of the game. The lights are as they were.
- A device that drops off USB no longer freezes every light and the 3D view for seconds: the others carry on.
- **Logitech G560:** effects no longer make the speaker drop off USB, with its sound. Its light colours now change at most
  18 times a second; all other devices keep their full speed.
- A layer whose game or player is linked says **not started** on its card while nothing plays.
- **Minecraft Room Ambilight** has a **Colour boost** (Colour tab, 60% to start with): the game's pale blue sky
  looked white on LEDs. 0% gives the game's exact colours.
- **Minecraft Room Ambilight** puts the game in your room at its real size, 1 block = 1 metre: walls, ground and
  torches light up where they are, air stays dark, and the sky and far view show at the ceiling instead of in
  front of your face. **Real distance** sets how much; 0% is the old way. Needs the new Minecraft mod.
- **Minecraft Health, Hunger, Air and Durability** share one simple choice: **Show as** one colour, a bar across the room
  or a bar on each device. LEDs per heart did nothing and is gone, and so is gradient strength: use Brightness. Pick
  your bar again after this update. **Damage flash** has clearer names, and no settings that do nothing.
- Lights can no longer strobe: more than three flashes a second glide into a steady glow instead, in every
  effect, action, film and game.
- A particle engine on the graphics card: thousands of sparks and flames that drift, swirl and light the whole
  room (`particles:`).
- Looks can be real light that reaches every LED in the room (`finish: light`), and can start moving at once
  (`speed:`).
- **Screen Mirror** starts with your main display only. **Add** and **Remove** choose which displays light the
  room; **Enabled** still switches one off for a while.
- Game wrapper cues swell and fade; none of them flash.
- The tetrahedron volume shape shows on the room grid.
- Rooms and profiles last saved before 0.4.0 can no longer be opened, and are left untouched. To keep one, open and
  save it with 0.5.0 first.
- Effects show only the settings the chosen mode uses, and settings that did nothing are gone or work now. Needs
  the newest looks from the presets.
- **Smoothing** works the same in every effect and takes the same time on a slow or a busy computer.
- Lightning is softer.
- **Action Editor timeline:** Ctrl+drag copies, Ctrl+click adds to the selection, and Escape puts a drag back. It is
  sharp on scaled screens, follows a light theme and redraws much less while scrubbing. The curve and gradient bars
  work from the keyboard.
- A device that isn't connected stays in the room as "(not connected)" and keeps its place, zones and settings.
- New screens start in the middle of the room; they were placed below the floor.
- **Fit layout** in the custom layout editor works on all layers together.
- Effect files described by JSON in the Action Editor toolbox and action packs older than version 5 are no longer read.
- Spelling: "Colour" everywhere.
- Minecraft mod 0.14.0 is for Minecraft 26.4.1 and works with its new Vulkan graphics as well as OpenGL.
- Browser extension 0.4.2 knows HBO Max. Minecraft mod: **Cancel** in its settings really cancels, joining a
  world no longer flashes as if you were hurt, and saving settings doesn't reconnect. Install both with this version.

### Fixed
- **Resolution** below 100% no longer lights up the whole room when an effect fills only a part of it, and lights at
  the edge of the effect stay on.
- Picking **Rainbow** gives a rainbow, and your own colours show, in every effect. Several looks (the
  hologram box, Plasma, Hex Lattice, Spiral and more) only showed a few shades.
- Some settings went back to their defaults when a profile loaded: speed, brightness, smoothing, pattern
  size, path, plane and the ticked surfaces.
- Audio Paint Brush listens to the sound range you pick; it always used the same three bands.
- Audio Level's **Edge softness** changed by itself on load, and Audio Pulse and Bass Punch had two
  **Pulse colour** lists.
- A look that can't run says so under its settings, with the reason. It used to just stay dark.
- The mouse hint in the 3D view can be read in a light theme. **Edit**, **Preview** and **Export** under Actions are
  off while there is no action to use them on.
- Room Ambilight smoothing and the Screen Mirror travel delay depended on how busy the computer
  was. They take the time you set, and the delay uses much less memory.
- An action script clip with an empty colour list could crash OpenRGB.
- Stopping Reactive on Windows could freeze OpenRGB for good.
- The lights come back by themselves after the graphics card starts again (a driver update, a crash of the driver).
- Reactive waits until it knows you are not in a password field before it takes any keys, and forgets
  presses that nothing has drawn after half a second. On Linux a missed answer from the system no
  longer counts as "screen unlocked".
- Locking the PC with Win+L (or a "run as administrator" prompt) left keys lit as if still held.
- With **Grid spacing** set to anything but 10 mm, positions shown and typed in mm were wrong, in the wizard too.
- A room file that can't be opened is never saved over, and picking a damaged one can no longer crash OpenRGB.
- A damaged room size in a saved layout could crash OpenRGB. The size is now held to 10 cm to 1 km.
- Turning the plugin off and on in OpenRGB's settings no longer empties your layout and effects:
  they come back as they were, unsaved changes included.
- **Rooms and devices**
  - OpenRGB looking for devices again could crash the plugin, the setup wizard or the light view, or drop and mix up
    devices, zones and custom layouts. Removed devices stay removed, and resized zones get their new LED count.
  - With several zones or LEDs of one device in the room, only the first came back when a room loaded.
  - Deleting a device, screen or point could leave zones, targets, emitters and the anchor pointing at the wrong thing.
  - **Clear all** left props and linked points visible.
  - Ctrl+click in the 3D view lost the rest of the selection, and the view could select the wrong device after one
    was removed.
  - A linked reference point stays on its screen when you move the screen with the sliders.
  - The wizard's test lights stayed on after the **Test** step.
- **Custom layouts**
  - Importing a layout from the plugin's own folder destroyed it, and a broken import replaced a good layout.
  - A replaced layout came back after a restart. A name of only spaces is refused.
  - Importing a second model with the same file names replaced the first one's files.
- **Effects**
  - An effect's own colours and saved action colours came out grey.
  - Effects loaded with a profile didn't show their box, placement and zone until you picked them again.
  - Screen Mirror read the wrong part of a scaled or turned screen.
  - The Minecraft damage flash came from the wrong side.
  - An iCUE flash kept starting over, and a broken cue file could crash OpenRGB.
- **Action Editor**
  - Pasted, duplicated and moved clips could hide behind another in the same lane, and pasting a group changed its
    spacing. A tiny mouse shake moved a clip.
  - Pulling a clip over other rows deleted clips that looked the same.
  - Swapping two controllers under **Map** merged them.
  - A first save that failed counted as saved, and closing with **Discard** asked twice and left the preview playing.
  - **Delete** in the motion table removed the whole clip.
  - The gradient menu could crash OpenRGB.
- Triggers could fire as soon as OpenRGB started, and one broken action or trigger file stopped the others loading.


## 0.5.0 (23 December 2026)

### Simpler downloads
- One zip per computer, named like OpenRGB's own downloads
  (`OpenRGB3DSpatial_<version>_Windows_64.zip`, `..._Linux_AppImage_64.zip`, `..._macOS.zip`).
  Each has a `READ ME FIRST.txt` and two numbered folders: what to copy, and what to install.
- Movie Sync comes as its own zip with a `READ ME FIRST.txt`. The game wrappers have a repo and
  downloads of their own, with one ready folder per tested game:
  [OpenRGB3DSpatialGameWrappers](https://github.com/Wolfieeewolf/OpenRGB3DSpatialGameWrappers).

### Game wrappers (new)
- Games that drive lighting through **amBX, Razer Chroma, Logitech, Alienware LightFX or
  Corsair iCUE** now light your whole room: copy one small file from the game wrappers zip into
  the game's folder and add **Game wrapper capture**. No vendor software is needed. Which file
  goes with which game: [supported games](https://github.com/Wolfieeewolf/OpenRGB3DSpatialGameWrappers/blob/main/SUPPORTED_GAMES.md).
- amBX games also send **wind and rumble** to amBX fans and the wrist rumbler.
- **Game kits** for the amBX wrapper: Medal of Honor: Airborne feels hits by side, distance and
  height, the jump and parachute, cutscene shakes, explosions and planes, a shot of its own for
  every gun, and weapon handling in the hand that does it (bolt, magazines, the Garand's ping). Kits for Oblivion and
  Assassin's Creed are ready to try.
- Games with no lighting of their own can light the room from their picture, 32-bit and 64-bit
  (single-player only).
- **LightFX** games light all 27 positions of the LightFX SDK (front to rear, left to right, low to
  high), with their fades and pulses. The panel shows them by the SDK's own names.
- A game that uses two lighting systems at once: the panel stays on the system that has your lights (it used to
  jump between the two, and a click could change the other one's map). Two different games running no longer
  count as one game with two systems.
- With a **Game wrapper capture** layer the lights start by themselves when a game starts sending;
  Stop keeps them off until the next game.
- New games start on your **matching devices**: keyboard on keyboards, mouse on mice, and so on for
  mats, headsets, keypads and speakers. No match, no light. Reset brings these back.
- Games that send only a few pictures a second (DOOM sends five) fade from one to the next.
- The game wrapper files write no log and have no debug switches in them.
- One `winmm.dll` covers every amBX game; the game's own files are never replaced.
- Linux (Steam Proton / Wine): should work, untested. See `Documentation/GAME_WRAPPERS.md`.
- The panel shows the running game with its art and has **Live**, **Lights**, **Feel** and
  **Setup** tabs. Each game keeps its own **game map** (which of your lights show each
  channel), saved as you change it.
- Our own amBX mod for **Metamorphabet**: lights, wind and rumble made for every letter, in the
  colours of what you touch and at the place where it is. Drag the elephant and the rumble goes
  with it; blow a ball up and the rumble grows, let go and the air rushes out. Light changes are
  soft and can never flash more than three times in a second.

### Rooms and setup
- **Named rooms**, shared by OpenRGB profiles. **+** next to the room picker opens a window to
  run the setup wizard, copy a layout you have, or start a plain room.
- **Setup wizard:** measures the room, where you sit, your screens, devices and strips step by
  step, with pictures and "What to do" notes on each step, guided strip drawing, and a
  **Test** step before Finish.
- **Spatial anchor** starts on **Automatic**: the middle of the lights an effect fits itself to, or where you sit when it
  fills the whole room. Any other choice moves the middle of every effect that has one, however it is fitted.
- Room size tops out at 10 m.

### Custom controllers
- **Basic / Advanced tools:** the editor opens in a Basic view (grid, size, rotate, flip).
- Saved layouts open **view only** until you press **Allow editing**; scrolling over an
  unfocused box no longer changes it.
- **Find layout:** builds a layout from what a Windows Dynamic Lighting (LampArray) device
  reports about itself.

### Interface
- **Effect Library and Effect Layers** are two cards on the left again. Press + on an effect to add
  it and − on a layer to remove it. Each layer shows ON / OFF, its zone and its blend mode in words, and the blend menu says what
  each mode does. New layers start with Add, so they no longer hide the ones above them.
- Moving a layer no longer changes its zone. Alt+Up / Alt+Down moves it, Space turns it on or off.
- A layer you turn OFF leaves the 3D view and the lights at once.
- **Start / Stop** on the effect's own card, beside its Running chip. ON / OFF in the layer list only
  shows or hides that layer.
- No style sheets anywhere: every panel follows OpenRGB's light or dark theme.
- The meter bars on the Minecraft and Game wrapper cards are one shared bar.

### Fixes
- Plugin turned off and on again (or after sleep): the lights come back, and picking an effect no
  longer crashes.
- Effects from the presets folder no longer write past the end of memory.
- One damaged value in a saved profile is skipped; before, it could crash OpenRGB on Start.
- Layers hidden under a Replace layer are no longer worked out, and **Game wrapper capture** uses far
  less of the processor.
- The Linux AppImage download is built with the AppImage's own Qt version (6.8.2).
- Linux: each change is now started in real OpenRGB on Debian, Arch, CachyOS, Fedora, the Flatpak and
  the 1.0 and 1.1 AppImages, with pretend devices.

## 0.4.0 (6 December 2026)

### New card UI
- **Effect layers as cards:** one-line layer rows with an icon, status dot, blend badge and eye
  toggle; a real **Add layer** picker; + and - buttons under the list. Layers that target the
  same zone share a small card headed with the zone name ("All controllers", a zone, or a
  controller), so it is easy to see which zone has which effects. Right-click a layer for a
  **Zone** menu; dropping a layer among another zone's layers moves it to that zone.
- **Effect settings:** tabs and open tiles instead of folding sections, help behind an (i),
  one-line slider rows. A **Placement** tile with Move / Size / Turn that follows the 3D box
  (in centimetres).
- **Setup tab:** the Room, Grid and Scene object panels use the same tiles.
- **Controller cards:** plain bold name with a muted line under it ("Custom controller",
  "2 zones · 40 LEDs free"), flat icon buttons (+ add, - remove, pencil edit). Click anywhere
  on a card to select it; picking one from a card replaces the 3D selection. The lists fill
  their boxes.
- **Object Creator:** one card with tabs (Layouts, Points, Displays, Props, Zones, Actions,
  Triggers) that wrap onto a second line in a narrow panel. Every page has the same layout:
  list, a full-width New button, then Edit / Delete.
- **Fewer pop-ups:** reference points, display planes, scene props, zones and triggers open
  their create / edit form in a tile under the list. New zone is one form (name and
  controllers) instead of three pop-ups.
- **Custom Controller editor:** settings in tiles on the right, a window that fits its
  contents, and minimise / maximise buttons.
- Painted from the OpenRGB theme (no style sheets), in light and dark themes.

### 3D view
- **Tool strip** on the left (Move, Turn, Size, Skew, Free move, Grid snap), **view buttons**
  on the right (Frame selection, Reset view, Keys and mouse) and a one-line mouse hint replace
  the paragraph of help above the view. Each can be turned off in Grid settings.
- **Grid spacing** only changes the floor grid and snap (1-1000 mm). The world unit stays
  10 mm, so changing it no longer moves or resizes anything in the room, and the gizmo keeps
  its size. Layouts saved with another scale are converted once on load.

### Clearer names
- "LED spacing" is now **Distance between LEDs** ("LED gap" on the controller cards).
- The effect's "Size" is now **Pattern size** (how big the pattern's details are; where the
  layer lights is set in Placement).

## 0.3.0 (5 December 2026)

### Movie Sync with streaming services
- **Netflix, Prime Video, Crunchyroll, Disney+, Stan, Binge, YouTube, Paramount+, Max and
  Apple TV:** cue scripts play in time with the stream (pause, seek, speed and ads followed).
  A browser extension reports what is playing and where; only timing and IDs are used, the
  picture (DRM) is never touched. Cue files go in `movie-sync/streams/`.
- **Browsers:** Chrome, Edge, Brave, Opera, Vivaldi and Firefox 128+, on Windows, Linux and
  macOS; also the Netflix and Prime Video "apps" on Windows (they run Edge extensions).
- **Without the extension:** Windows media controls and Linux MPRIS are followed by title and
  length.
- **Now Playing panel:** artwork, show, season, episode, rating, genres, advisories and
  synopsis from the service; a cue timeline with the service's intro, recap and end-credits
  marks; next cue; an activity log of everything Movie Sync did; connection lights.
- **Intro, recap and end credits:** pick a look to hold during each (works without a cue
  file).
- **Photosensitive titles** are noted; an optional setting (off by default) blocks
  photosensitive looks while a marked title plays.
- **Lights delay** for TVs and Bluetooth audio that lag (or slow LED devices).
- **VLC through OpenRGB's SDK server:** the VLC scripts (presets repo) reach Movie Sync through
  OpenRGB's SDK server (port 6742) instead of port 27180, like the Minecraft mod, and VLC's
  messages and the author window say when the SDK server isn't started, the plugin isn't
  loaded or Movie Sync isn't running. The browser extension stays on HTTP 27180.
- **Several Movie Sync effects at once:** they share the Script API port instead of the second
  one failing with "API failed", and every cue, stream report and VLC request reaches all of
  them.

### Minecraft (mod 0.12.1, Minecraft 26.3)
- **Through OpenRGB's SDK server:** the mod is an OpenRGB SDK client (OpenRGB's own network
  protocol, port 6742) and OpenRGB hands its packets to the plugin. Replaces the plugin's own
  UDP port 9876, the shared-memory frame file and the config file. Start the server in
  OpenRGB's **SDK Server** tab; the status card and the Mod Menu say when it can't be reached.
  The mod's network work runs on its own threads (the game never waits on it), and it draws no
  pictures while no Room Ambilight layer runs. Needs mod 0.12.0 with this plugin.
- **Room Ambilight from six game pictures:** the mod draws one extra small view per frame
  (front, right, back, left, up, down) with the game's own panorama mode, so every LED shows
  what the game really draws in its direction from the player's eyes: mobs, plants,
  particles and lighting, 1:1, also in third person. Replaces the per-LED ray sampler.
- **True 1:1 scale:** one block is one metre in your room; **Facing** turns the game to match
  where you sit.
- **Picture size** and **Read-back size** settings in the plugin (bigger = sharper, more GPU).
- **Status card:** bars for Game, Look-around, Player data, Room colours and Your LEDs, with
  short tooltips. The Mod Menu has a status page with the front picture and LED colours.
- Settings changes in the plugin reach the mod at once.

### Performance: LEDs keep up while gaming
LED updates used to drop to 12 a second with a game running; they now reach 60 with OpenRGB
minimised and 40 or more with it open.
- **Device output:** each device gets its own sender thread (public OpenRGB API only), so a
  device busy with a hardware write no longer holds up the effect loop or the other devices.
  Only changed LEDs are sent, everything again once a second. Effects, Actions, Triggers and
  Movie Sync all send this way.
- **3D view room grid overlay:** the point lattice (up to 70k points) is rebuilt only when the
  room bounds change, not on every effect frame; that rebuild held the LEDs at 12-15 a second
  with the 3D view open.
- **GPU read-backs never wait:** Volume and Shader Field LED colours come back through fenced
  buffers; while the GPU is busy the LEDs keep the newest finished result for a frame or two.
  The Volume colour finish runs on the GPU right after the colour pass (one read-back, not
  three steps).
- **One GL context switch per frame**, and none when no layer uses the GPU.
- **Only on change:** LED positions, the Minecraft room config, the Reactive layout, room
  blockers, 3D view device geometry and prop meshes are rebuilt when something is edited, not
  every frame. Action packs are cached after the first read.
- **Rate caps:** Screen Mirror follows its FPS setting (at least 60) instead of forcing 240; the
  3D view redraws about 30 times a second while effects run; game listeners run only with a
  Minecraft layer in the stack; Movie Sync checks media controls less often when nothing plays.
- **Minecraft mod and browser extension:** less work per frame and fewer messages (behaviour
  and the game's look unchanged).

### Light
- One light engine for the Real light overlay and Emitter + relay: light is blocked by
  blockers (ray maps per light), falls off like real light, and **Room exposure** sets the
  overall brightness.
- **Lumens per device:** set how bright each device really is (custom controller editor and
  regular devices), with sensible defaults per device type.

### Fixes
- OpenRGB could crash when a device dropped off USB or was unplugged while effects ran (seen with
  a Logitech G560): OpenRGB deletes that device straight away, and the plugin's LED sender still
  used it. The plugin now lets go of every device as soon as OpenRGB reports the list changed.
- Minecraft mod 0.12.1: with Room Ambilight on, the world could stay lit like night under a day
  sky (e.g. after sleeping). The mod's extra view used up the game's lightmap refresh; it no longer
  does, so the game looks exactly as without the mod.
- Plugging in or removing a device while effects run could crash OpenRGB: nothing touches a
  device from the start of OpenRGB's rescan until the new list is in place.
- Action field, particle and ribbon clips could show another device's (or lane's) colours.
- Pure white LEDs were read back from the device in the 3D view.
- Scene prop meshes could draw as scattered points after Qt re-created a window's GL context.
- Edits to an imported prop model did not show until another change.
- Gap above the canvas in the custom controller editor.
- Sheared room label text in the viewport on some GPUs.
- Blockers on custom controllers (rays now stop inside the box and count the device's own
  housing).
- Linux install script: checks for cmake and gives per-distro package hints.
- First run: the plugin no longer fails to load when OpenRGB has no settings saved for it yet.
- Building: Assimp is built when qmake runs (a parallel make could compile mesh import
  before its headers existed), with the compiler of the qmake spec. On Arch / CachyOS the
  CMake 4 compatibility setting now applies and Assimp's own warnings stay quiet; Assimp and
  OpenRGB submodules updated.
