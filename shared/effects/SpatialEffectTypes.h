// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALEFFECTTYPES_H
#define SPATIALEFFECTTYPES_H

#include <cstdint>

/** How the effect settings panel is assembled in the stack UI. */
enum class SpatialEffectSettingsLayout : uint8_t
{
    Full = 0,
    CustomOnly = 1,
};

enum ReferencePointType
{
    REF_POINT_USER          = 0,
    REF_POINT_MONITOR       = 1,
    REF_POINT_CHAIR         = 2,
    REF_POINT_DESK          = 3,
    REF_POINT_SPEAKER_LEFT  = 4,
    REF_POINT_SPEAKER_RIGHT = 5,
    REF_POINT_DOOR          = 6,
    REF_POINT_WINDOW        = 7,
    REF_POINT_BED           = 8,
    REF_POINT_TV            = 9,
    REF_POINT_CUSTOM        = 10
};

enum ReferenceMode
{
    REF_MODE_ROOM_CENTER    = 0,
    REF_MODE_BOX_CENTER     = 1, /* the middle of what the effect fills */
    REF_MODE_CUSTOM_POINT   = 2,
    REF_MODE_TARGET_ZONE_CENTER = 3,
    REF_MODE_WORLD_ORIGIN   = 4,
    REF_MODE_LED_CENTROID   = 5
};

enum SurfaceMask
{
    SURF_FLOOR   = 1,
    SURF_CEIL    = 2,
    SURF_WALL_XM = 4,
    SURF_WALL_XP = 8,
    SURF_WALL_ZM = 16,
    SURF_WALL_ZP = 32,
    SURF_ALL     = 63
};

#endif
