// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALEFFECTTYPES_H
#define SPATIALEFFECTTYPES_H

#include <cstdint>
#include <string>
#include <vector>
#include "LEDPosition3D.h"
#include "RGBController.h"

enum SpatialEffectType
{
    // Sparse IDs kept for stability; library identity is class_name, not this enum.
    SPATIAL_EFFECT_FOLDER_VOLUME = 0,
    SPATIAL_EFFECT_SHADER_FIELD = 13,
    SPATIAL_EFFECT_SCREEN_MIRROR = 21,
    SPATIAL_EFFECT_MC_HEALTH = 29,
    SPATIAL_EFFECT_MC_HUNGER = 30,
    SPATIAL_EFFECT_MC_AIR = 31,
    SPATIAL_EFFECT_MC_DURABILITY = 32,
    SPATIAL_EFFECT_MC_DAMAGE = 33,
    SPATIAL_EFFECT_MC_ROOM_AMBILIGHT = 34,
    SPATIAL_EFFECT_REACTIVE = 35,
    // Additional engines (e.g. Movie Sync) may use local type ids in their .cpp;
    // library identity is class_name, not this enum.
};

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
    REF_MODE_USER_POSITION  = 1,
    REF_MODE_CUSTOM_POINT   = 2,
    REF_MODE_TARGET_ZONE_CENTER = 3,
    REF_MODE_WORLD_ORIGIN   = 4,
    REF_MODE_LED_CENTROID   = 5
};

enum class SpatialMappingMode : int
{
    Off = 0,
    SubtleTint = 1,
    CompassPalette = 2,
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
