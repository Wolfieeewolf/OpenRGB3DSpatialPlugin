// SPDX-License-Identifier: GPL-2.0-or-later
// How game events feel, the same in every game: fans, rumble and light accents for
// hits (by side, distance and height), wind, shakes, timed scenes and controller
// rumble. Angles are radians from where the player looks, 0 ahead, + to the right.
#ifndef OPENRGB_AMBX_FEEL_H
#define OPENRGB_AMBX_FEEL_H

#include <cstdint>

namespace AmbxFeel
{
/** Once per frame the game shows, before anything of that frame. `game` is for the log. */
void Frame(std::uint32_t now, const char* game);

/** Play an event's effect, and release what it ends. Unknown events do nothing. */
void Trigger(const char* event);

/** The view shakes this frame: 1 = an ordinary blast, 0.1 = an idling truck. */
void Shake(float strength);
/** The same for a hit from `angle`; `began` on its first frame. */
void HitShake(float strength, float angle, bool began);
/** Where the last hit's shooter stood: metres and radians up; metres < 0 = not known. */
void HitRange(float metres, float rise);

/** Air of the player's own movement comes from `angle` (kept for 2 s). */
void WindFrom(float angle);

/** A scene from the effects text is at this many seconds; call every frame. */
void SceneAt(const char* name, float seconds);

/** The game set a controller's rumble motors (0..65535; left = the heavy one). */
void PadRumble(unsigned pad, std::uint16_t left, std::uint16_t right);

/** Add effects text over the standard ones (same names replace). Returns bad lines. */
int LoadFx(const char* text, const char* file);

/** Light thread, ~30 Hz: adds what plays now. Fan / rumble / speed take the strongest
 *  per cell (callers pass zeros); light accents blend over grid27 (COLORREF, 3 layers
 *  x 9 cells). Returns true while anything plays. */
bool Mix(std::uint32_t now, std::uint32_t* grid27, float* fan9, float* rumble9, float* speed9, std::uint8_t* wave9);
} // namespace AmbxFeel

#endif
