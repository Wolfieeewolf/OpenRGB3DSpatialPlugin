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

struct Sample
{
    float r = 0.f;
    float g = 0.f;
    float b = 0.f;
    bool from_map = false;
};

bool Evaluate(const GameLightingBridge::LightingSnapshot& snap,
              float age_sec,
              float time_sec,
              float x01,
              float y01,
              float z01,
              Sample& out);

} // namespace CgCueMap

#endif
