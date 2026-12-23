# OpenRGB 3D Spatial LED Control

A plugin for [OpenRGB](https://openrgb.org/) that treats your RGB devices as one 3D room rather than separate strips.

Each device is placed in a 3D model of your room at its real position and size. Effects are then calculated for the room as a whole, so a wave or colour field travels across every device in its path: keyboard, PC case, monitor, light strips and walls. The project was inspired by the Philips amBX ambient lighting system.

## Status

The plugin is in alpha.

* **Windows:** tested and in daily use.
* **Linux:** supported, with less testing than Windows. See [Linux notes](#linux-notes).
* **macOS:** builds, but is experimental and untested. Audio effects are not available.

Some effects and parts of the interface are still being worked on. Bug reports are welcome.

## Features

* Place devices in a 3D room model using real-world sizes in millimetres
* Effects that play across the whole room, layered in a stack with blend modes
* Grid overlay in the 3D view with two modes: **Effect field** shows each room effect's own 3D shape exactly as the LEDs sample it, and **Real light** shows the room lit by what every LED is actually showing (all effects, Action Editor layers, blends, trails, triggers and Movie Sync combined), with an adjustable light reach
* Emitter + relay room output: chosen devices (the emitters) light the others (the receivers) the way real light spills into a room. Light fades out with distance, mixes in linear light, and is blocked by walls, props and light blockers. Receivers follow whatever the emitters show: any effect, Action Editor shows, triggers or Movie Sync, whether or not the effect stack is playing. It uses the same falloff and colour mixing as the Real light overlay.
* Audio-reactive effects
* Screen Mirror (Ambilight): screen colours carried outward from the monitor into the room
* Reactive effects: waves that start at the key, mouse button or gamepad button pressed
* Actions: a timeline editor for your own light shows
* Triggers: play an action on a system or game event
* Movie Sync: lighting cues in time with video in VLC and on streaming services (Netflix, Prime Video, Crunchyroll, Disney+, YouTube and others) through a browser extension, with a Now Playing panel
* Minecraft integration: a Fabric mod draws the game around the player, so every LED shows what the game shows in its direction (Room Ambilight), plus health, hunger, air and damage effects
* Custom controllers: group devices, for example a PC case with its fans and RAM inside. The editor opens in a Basic view (grid, size, rotate and flip); Advanced tools adds layers, light blockers, copy and paste, and viewport options. Saved layouts open view only until you press Allow editing; scrolling over an unfocused box never changes it, and shrinking a grid asks before it removes LEDs or blockers
* Layouts and effect stacks are saved in OpenRGB profiles

## Requirements

* OpenRGB 1.0 with Qt 6 (Plugin API 5). Earlier versions and Qt 5 builds are not supported.
* A GPU with OpenGL 4.1 or newer (the effects use it), and Direct3D 11 on Windows.

## Installation

Get everything from the [latest release](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/releases/latest).

1. **The plugin:** download the zip for your computer, unzip it and follow `READ ME FIRST.txt` inside (two folders, two steps).

   | Computer | Download |
   | --- | --- |
   | Windows (64-bit) | `OpenRGB3DSpatial_<version>_Windows_64.zip` |
   | Linux (OpenRGB AppImage) | `OpenRGB3DSpatial_<version>_Linux_AppImage_64.zip` |
   | macOS (experimental) | `OpenRGB3DSpatial_<version>_macOS.zip` |

2. **The effects:** the plugin contains none. Download [OpenRGB3DSpatialPresets](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPresets) (**Code → Download ZIP**) and copy its folders into:

   | OS | Folder |
   | --- | --- |
   | Windows | `%AppData%\OpenRGB\plugins\settings\OpenRGB3DSpatialPlugin\` |
   | Linux / macOS | `~/.config/OpenRGB/plugins/settings/OpenRGB3DSpatialPlugin/` |

   Restart OpenRGB. An empty Effect Library means this step is missing.

3. **Extras, only if you want them:** the Minecraft mod (`.jar`), and the `Movie_Sync` zip (browser extension for streaming services). For amBX, Razer Chroma, Logitech, LightFX and iCUE games (Windows), get the files from [OpenRGB3DSpatialGameWrappers](https://github.com/Wolfieeewolf/OpenRGB3DSpatialGameWrappers/releases): they go in the game's folder.

### Linux notes

* The release `.so` is built for the OpenRGB AppImage. With a distribution package of OpenRGB (Arch, CachyOS, Fedora and others), build the plugin against your system Qt with `scripts/install-linux-user.sh` and do not add the `libQt6*.so.6` files. Build it again after a Qt update such as 6.8 to 6.9.
* The Flatpak version of OpenRGB needs a plugin built with its own Qt (`org.kde.Sdk//6.10`); there is no download for that yet.
* Audio effects need `pactl` and `parec` (the `pulseaudio-utils` package, or `libpulse` on Arch). They work with PulseAudio and PipeWire.
* Reactive effects read input devices directly, which requires your user to be in the `input` group.
* On Wayland, Screen Mirror asks once which monitors to share. It needs PipeWire and xdg-desktop-portal, which most desktops include.

## Getting started

1. **Grid Settings:** enter the size of your room or desk area in millimetres, or press **Wizard...** under the room picker to measure it step by step (on a room that is already set up it asks first, then starts from what is there). To add another room, press **+** next to the room picker: use the setup wizard (it measures the room, where you sit, your screens, devices and strips step by step while a small 3D view builds up), copy a layout you already have (all of it or just some parts), or start a plain 3 x 3 m room and set it up by hand. The first time you open the tab with an empty layout, a welcome offers to run the wizard (or skip it). Before Finish, the wizard's **Test** step sweeps a rainbow band across your real lights and the 3D view (left to right, front to back, floor to ceiling) so anything placed wrong shows up; **Fix it** takes you to that device's or strip's settings and **Back to Test** returns. On the Finish page, **Edit** opens a step and **Back to Finish** returns. For an angled screen, measure its left and right ends to the front wall and the wizard works out the turn (**Face me** gives you the two distances instead). On the Devices step, press **+** on a device to place it; click a device to see its settings. The wizard sets up the basic layout for most rooms; fans, GPUs and LEDs in layers or 3D shapes go in as a simple shape, so for an exact layout build them in the custom controller editor (before or after the wizard). Pick mm, cm or inches with **Measure in** at the bottom of the wizard (it is remembered); each step starts with a short "What to do" list, and **Back** shows a step's how-to picture again. The Setup tab's **Wizard** page also turns the how-to pages on or off and picks the units.
2. **Setup:** select devices under **Available Controllers** and choose **Add to 3D scene**, or press the marker button on a device card to place it with the wizard (it lights the device so you know which one you are measuring).
3. **3D view:** select each device and move it to its real position with the gizmo, or enter exact values in the side panel.
4. **Run:** press **+** on an effect in the **Effect Library** to add it as a layer, then **Start all**. Add more to stack them; a layer's settings are on the right.

The closer the layout matches your room, the better the effects line up. Unless set otherwise, LEDs are spaced 10 mm apart.

### 3D view controls

| Input | Action |
| --- | --- |
| Right-drag | Orbit |
| Middle-drag, or Shift + right-drag | Pan |
| Mouse wheel or trackpad pinch | Zoom |
| Left-click | Select |
| W / E / R | Move / rotate / scale gizmo |
| Q | Snap to grid |
| F / Home | Frame selection / reset camera |
| Delete | Remove the selected device from the scene |

## Documentation

* [Wiki](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/wiki): [Getting Started](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/wiki/Getting-Started), [FAQ](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/wiki/Frequently-Asked-Questions), Screen Mirror and Minecraft guides.
* Developer documentation, including how effects are rendered and how to write your own, starts at [How It Works](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/wiki/How-It-Works).
* File formats and contracts that ship with the code are in [Documentation/](Documentation/).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) and [Building from Source](https://github.com/Wolfieeewolf/OpenRGB3DSpatialPlugin/wiki/Building-from-Source). When reporting a bug, please include your OS, OpenRGB version, plugin version, GPU and the OpenRGB log.

GitHub is the main repository; GitLab is a mirror.

## License

GPL-2.0-or-later, the same as OpenRGB. See [LICENSE](LICENSE). Third-party components and credits are listed in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

## Support

I make this plugin mainly for myself, because it's fun. If you find it useful too and want to buy me a pizza, thank you, that's really nice!

A pizza is only ever a thank you. It doesn't pay for a bug fix or a feature, or move one up the list. Bug reports and ideas are welcome from everyone, pizza or not.

<a href="https://buymeacoffee.com/wolfieee"><img src="https://img.buymeacoffee.com/button-api/?text=Buy%20me%20a%20pizza&emoji=%F0%9F%8D%95&slug=wolfieee&button_colour=FFDD00&font_colour=000000&font_family=Cookie&outline_colour=000000&coffee_colour=ffffff" alt="Buy me a pizza" /></a>
