// SPDX-License-Identifier: GPL-2.0-or-later
// Per-game event hooks (ambx_gamehooks.cpp): our own take on Philips' Gaming FXGen
// per-game add-ons (Fx0NN.dll) for games that had no amBX code of their own.
#ifndef OPENRGB_AMBX_GAMEHOOKS_H
#define OPENRGB_AMBX_GAMEHOOKS_H

#include <cstdint>

namespace AmbxGameHooks
{
/** From the game's Present / swap (outer call only, game's render thread):
 *  installs the hooks for a known game build on the first call, then turns
 *  the values they saved into named events. Cheap when the game is unknown. */
void OnFrame();

/** The game set a controller's rumble motors (XInputSetState, 0..65535; left = the
 *  heavy one). Games time these to what happens on screen, cutscenes included, so
 *  they drive the amBX rumble of games that have no amBX of their own. */
void PadRumble(unsigned pad, std::uint16_t left, std::uint16_t right);

/** Each picture read from the game: its average brightness, 0..1. */
void Picture(float brightness);

/** Light thread, ~30 Hz: adds the event effects playing now. Fan/rumble/speed
 *  take the strongest per cell (callers pass zeros); light accents blend over
 *  grid27 (COLORREF, 3 layers x 9 cells). Returns true while anything plays. */
bool Mix(std::uint32_t now, std::uint32_t* grid27, float* fan9, float* rumble9, float* speed9, std::uint8_t* wave9);
} // namespace AmbxGameHooks

#endif
