// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef ROOMLAYOUT_H
#define ROOMLAYOUT_H

#include "LEDPosition3D.h"

#include <algorithm>
#include <cmath>

/** How any 3D look is laid out in its box. The shader has the same in roomLayoutAt (effects/volume.glsl);
 *  here it is for what a look knows about the lights. */
namespace RoomLayout
{

enum Mode : int
{
    AsMade = 0,
    AroundWalls,
    FromMiddle,
    MirrorSides,
    MirrorAll,
    FloorAndCeiling,
    UpsideDown,
    OnItsSide,
    LyingDown,
    kModes
};

inline const char* Name(int mode)
{
    static const char* const kNames[kModes] = {
        "As made",
        "Around the walls",
        "Out from the middle",
        "Mirrored, left and right",
        "Mirrored, all four walls",
        "Mirrored, floor and ceiling",
        "Upside down",
        "On its side",
        "Lying down",
    };
    return kNames[std::clamp(mode, 0, (int)kModes - 1)];
}

inline float Fold(float t)
{
    return 1.0f - std::fabs(t - 2.0f * std::floor(t * 0.5f) - 1.0f);
}

inline Vector3D At(int mode, const Vector3D& p)
{
    const float x = p.x * 2.0f - 1.0f;
    const float z = p.z * 2.0f - 1.0f;
    const float around = x * x + z * z < 1e-8f ? 0.0f : std::atan2(z, x) / 6.2831853f;
    switch(mode)
    {
    case AroundWalls:     return {1.0f - Fold(2.0f * around), p.y, 1.0f - std::max(std::fabs(x), std::fabs(z))};
    case FromMiddle:      return {std::min(std::hypot(x, z) / 1.4142f, 1.0f), p.y, Fold(2.0f * around)};
    case MirrorSides:     return {std::fabs(x), p.y, p.z};
    case MirrorAll:       return {std::fabs(x), p.y, std::fabs(z)};
    case FloorAndCeiling: return {p.x, 1.0f - std::fabs(p.y * 2.0f - 1.0f), p.z};
    case UpsideDown:      return {p.x, 1.0f - p.y, p.z};
    case OnItsSide:       return {p.y, p.x, p.z};
    case LyingDown:       return {p.x, p.z, p.y};
    default:              return p;
    }
}

/** How long the look's own box then is each way, from how long the box in the room is. */
inline Vector3D Proportions(int mode, const Vector3D& size)
{
    switch(mode)
    {
    case AroundWalls:     return {size.x + size.z, size.y, 0.5f * std::min(size.x, size.z)};
    case FromMiddle:      return {0.5f * std::hypot(size.x, size.z), size.y, size.x + size.z};
    case MirrorSides:     return {0.5f * size.x, size.y, size.z};
    case MirrorAll:       return {0.5f * size.x, size.y, 0.5f * size.z};
    case FloorAndCeiling: return {size.x, 0.5f * size.y, size.z};
    case OnItsSide:       return {size.y, size.x, size.z};
    case LyingDown:       return {size.x, size.z, size.y};
    default:              return size;
    }
}

}

#endif
