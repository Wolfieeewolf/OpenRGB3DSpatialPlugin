# Minecraft Room Ambilight: six game pictures

Room Ambilight always uses six game pictures drawn around the player. Every LED takes the colour
the game actually drew in its direction from the player's eyes (also in third person), all around:
mobs, grass, particles, lighting and (in principle) shader packs, 1:1.

## How it works (mod, `SixViewCapture`)

1. **One extra picture per frame**, in turn: front, right, back, left, up, down. Each face refreshes at
   frame rate / 6 (10/s at 60 fps).
2. **The game's own panorama mode** draws it (the mechanism behind the panorama screenshot): the
   player is turned to the face, `GameRenderer.update` / `extract` / `renderLevel` run with a 90-degree
   square view, then the player and window size are restored.
3. **Before the real frame**: the hook is the start of `GameRenderer.update`. Everything the extra
   view changes (camera, render state, window size) is set again by the real frame, so nothing reaches
   the screen. While it draws, `GameRenderer.mainRenderTarget()` returns our own target and
   `render3dHud` (hand, screen effects) is skipped. If the redirect ever fails, the capture switches
   itself off instead of drawing on the screen.
4. **Shrunk on the GPU**: the picture ("Picture size", 32..2048) is averaged down to the "Read-back
   size" (16..2048, default 256) by exact 2x2 halving passes (`RenderPipelines.TRACY_BLIT`); the last pass (`colour_and_distance.fsh`) also puts the distance in
   alpha: blocks from the eyes x 8, 255 = 32 blocks or more. The result is
   copied to a buffer and read a frame later (the game never waits).
5. **LED colours**: each LED's direction (player-local, yaw-locked) becomes a world point; it is
   projected with each face's own camera (stored with the face). The face showing it most centrally
   is used, clamped to its edge (faces drawn a few frames apart can leave a hair-thin gap at the
   joins: never black). LEDs are recoloured and published every time a face arrives.

6. **Real distance** (plugin, `mcAtLight` in `minecraft.frag`): 1 block = 1 m from the layer's anchor. A light
   shows its direction's colour in full when that block is as close as the light, and less the further
   behind the light it is, so air is dark. Whatever is far, sky included, shows up near the ceiling.
   The setting blends it with the plain picture (0%).

The room grid (3D view, "Effect field") shows places without a light too. While it draws, the plugin
adds a cube of 32 x 32 directions per face (`GridTexelFlat`) to the LED directions it asks for, so the
grid shows the game's own picture. Hidden, it asks for the lights only.

Plugin ↔ mod: config option bit `kOptSixView` (2), `reserved[24..27]` picture size,
`reserved[28..31]` read-back size. Frame header `reserved[0..11]`: game fps, extra pictures/s,
ms per picture ×100, picture size (uint16 each), read-back KB/s (uint32), shown on the status card.

## Cost

- CPU (render thread): the game preparing one extra world view per frame (chunk/entity extraction,
  draw commands). This is the "ms each" on the status card and cannot move to the GPU.
- GPU: drawing the view at Picture size, plus the halving passes (a fraction of a millisecond).
- Read-back: Read-back size² × 4 bytes per picture (256 → 256 KB; 60/s → 15 MB/s).

## Later: option 2, LED sampling on the GPU

Instead of reading back a shrunk picture, a small GPU pass reads each LED's spot (or averages its area)
straight from the face texture and writes only the LED colours (about 4 bytes per LED: roughly 1 KB per
picture), which is then read back. Removes the read-back and the CPU lookups almost entirely.

- Needs: a custom `RenderPipeline` + fragment shader (LED UVs per face in a uniform buffer or a small
  texture; output an N×1 target), area averaging via mip levels or a loop over the LED's footprint.
- Gain over the shrink: about 0.25 MB per picture and a few microseconds of CPU; not noticeable next
  to the extra world view itself. Worth it only if the status card shows read-back as a real cost.
- Risk: more code tied to Minecraft's rendering internals, more to keep working across updates.

## Not yet checked

- Sodium (replaces chunk rendering) and Iris shader packs (each extra view would also run the
  shaders: possibly expensive or not drawn the same).
