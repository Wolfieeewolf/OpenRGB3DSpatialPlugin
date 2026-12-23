// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef CG_CUE_MAP_H
#define CG_CUE_MAP_H

#include "Game/GameLightingBridge.h"

/**
 * Per-game iCUE CgSDK cue looks (OpenRGB-authored JSON, not Corsair packs).
 * Maps SemanticCue winner names → palette / animation / zone mask for the Cue
 * destination map. Unknown games/names fall back to wash RGB or a hash palette.
 */
namespace CgCueMap
{

/** A cue's look at one moment; the shader (layers/game_wrapper.frag) knows where it shows. */
struct Look
{
    float rgb[3] = {};
    float strength = 1.f;
    int zone = 0; /* 0 everywhere, 1 edges, 2 bar, 3 centre */
    bool sweeping = false;
    float sweep = 0.f; /* how far across the room, 0..1 */
    float sparkle_clock = -1.f; /* -1: no sparkle */
};

/** False when there is no cue. age_sec: since it came; time_sec: the effect's clock. */
bool Evaluate(const GameLightingBridge::LightingSnapshot& snap, float age_sec, float time_sec, Look& out);

} // namespace CgCueMap

#endif
