#ifndef CG_CUE_MAP_H
#define CG_CUE_MAP_H

#include "Game/GameLightingBridge.h"

#include <string>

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
    bool from_map = false; /**< true when a shipped/override JSON cue was used */
};

/** Normalize SetGame / file stem: trim, lower, strip path / .json. */
std::string NormalizeGameKey(const std::string& game_or_path);

/**
 * Evaluate the live SemanticCue into a wash colour for one LED/sample point.
 * @param age_sec  seconds since the current snapshot was received (event timing)
 * @param time_sec effect clock (looping ambient)
 * @param x01/y01/z01 room-normalized axes for zone masks / sweep
 */
bool Evaluate(const GameLightingBridge::LightingSnapshot& snap,
              float age_sec,
              float time_sec,
              float x01,
              float y01,
              float z01,
              Sample& out);

/** Drop cached maps (tests / hot-reload after editing LocalAppData override). */
void ClearCache();

} // namespace CgCueMap

#endif
