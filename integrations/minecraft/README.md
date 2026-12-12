# OpenRGB Minecraft Sender

Fabric client mod that sends telemetry (pose, vitals, damage) and **Room Ambilight** colours to the OpenRGB 3D Spatial plugin through **OpenRGB's SDK server** (OpenRGB's own network protocol, default `127.0.0.1:6742`). Start the server in OpenRGB's **SDK Server** tab (Start Server), or start OpenRGB with `--server`. Room Ambilight colours come from six small pictures the game draws around the player (one per frame, in turn), so every LED shows what the game really shows in its direction; see [`Documentation/MinecraftSixView.md`](../../Documentation/MinecraftSixView.md).

## Expectations (alpha)

This is **alpha**, same as the plugin — get a path working, polish later. Nowhere near a beta “supported configs” bar.

- **Vanilla** Minecraft + this mod is what has been exercised enough to call “works well enough.”
- **Not** meaningfully tested against large modpacks or shader/resource packs. Those can stutter, drop frames, show wrong colours, or fall over.
- Room Ambilight draws one extra small view of the world per frame; it still costs client time. Heavy packs, shader packs and large picture sizes make that worse.
- Code and docs here are largely AI-assisted / vibe-coded with little manual review. Expect rough edges and cleanup debt.

Current contract (mod **≥ 0.12.0**):

- Link: OpenRGB SDK client, plugin-specific packets to the plugin ([`Documentation/LocalAPI.md`](../../Documentation/LocalAPI.md) §2); network work on the mod's own threads, never the game's

- LED directions: cubemap texels `face × face × 6` (`kFlagCubemap`) published by the plugin
- Frame payload: **sparse LED texels only** (`kFlagSparseLedTexels`), plus live stats in the frame header
- Picture size and read-back size live in the **OpenRGB plugin** UI; Mod Menu toggles sending on/off and the vitals rate

Build:

```bat
gradlew.bat build
```

Output JAR: `build/libs/openrgb-minecraft-sender-<version>.jar`

**Mod Menu** (optional): telemetry on/off, Room Ambilight on/off, vitals tick rate, plus a status page (link, pictures per second, the front picture and the LED colours).

GitHub releases (`v*`) also publish that JAR next to the plugin packages — download it from the release page if you do not build locally.

Plugin-side Minecraft effects live under `engines/game/Minecraft/` (C++). Protocol and scale: [`Documentation/SpatialMeasurement.md`](../../Documentation/SpatialMeasurement.md). This folder is the in-game companion only.
