// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef STRIPPATTERNSURFACE_H
#define STRIPPATTERNSURFACE_H

namespace StripPatternSurface
{

/** How a pattern's strip is laid out in the effect's box: stripCoord01 in layers/layer.glsl. */
enum class UnfoldMode : int
{
    AlongX = 0,
    AlongY,
    AlongZ,
    PlaneXZ,
    RadialXZ,
    DiagonalXYZ,
    Manhattan01,
    EffectPhaseOnly,
    StaticRoomPlane,
    COUNT
};

}

#endif
