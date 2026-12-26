// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef STRIPPATTERNSURFACE_H
#define STRIPPATTERNSURFACE_H

namespace StripPatternSurface
{

/** How a pattern is laid out in the effect's box: kernelAt in effects/kernel.glsl. */
enum UnfoldMode : int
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
    AroundWalls,
    COUNT
};

}

#endif
