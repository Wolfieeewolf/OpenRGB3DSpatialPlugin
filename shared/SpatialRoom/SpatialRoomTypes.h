// SPDX-License-Identifier: GPL-2.0-or-later
// Room evaluation taxonomy: how an effect uses 3D layout (not game probe tinting).

#ifndef SPATIALROOMTYPES_H
#define SPATIALROOMTYPES_H

namespace SpatialRoom
{

/** How an effect interprets room coordinates (library / evaluator family). */
enum class SpatialRoomMode : int
{
    OriginField = 0,
    RoomMappedPattern = 1,
    EmissiveRelay = 2,
};

/** Per-effect coordinate basis (UI on spatial pattern effects). */
enum class SpatialRoomCoordinateMode : int
{
    EffectOrigin = 0,
    RoomMapped = 1,
};

/** Per-effect room output role (UI on spatial pattern effects). */
enum class SpatialRoomOutputRole : int
{
    Direct = 0,
    EmitterRelay = 1,
};

} // namespace SpatialRoom

#endif
