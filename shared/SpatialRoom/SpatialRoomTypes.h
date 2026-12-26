// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALROOMTYPES_H
#define SPATIALROOMTYPES_H

namespace SpatialRoom
{

/** Which lights a layer colours. */
enum class SpatialRoomOutputRole : int
{
    Direct = 0,       /* all it is aimed at */
    EmitterRelay = 1, /* its emitters, whose light then falls on the receivers */
};

} // namespace SpatialRoom

#endif
