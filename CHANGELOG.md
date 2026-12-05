# Changelog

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
