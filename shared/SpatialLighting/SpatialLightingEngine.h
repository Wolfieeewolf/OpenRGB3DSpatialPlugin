// SPDX-License-Identifier: GPL-2.0-or-later
// What stands in the way of light in the room: screens, props, walls and the custom controllers' blocker cells.

#ifndef SPATIALLIGHTINGENGINE_H
#define SPATIALLIGHTINGENGINE_H

#include "LEDPosition3D.h"
#include "SpatialLighting/BlockerGridOccluder.h"

#include <vector>

namespace SpatialLighting
{

/** A flat piece in the room, in room grid units: its corners, in order. */
struct OccluderQuad
{
    Vec3 corners[4];
};

void AppendDisplayPlaneOccluders(std::vector<OccluderQuad>& out, float grid_scale_mm);

/** Solid and Blocker faces of visible scene props (Glass skipped); a mesh is its box. */
void AppendScenePropOccluders(std::vector<OccluderQuad>& out, float grid_scale_mm);

void AppendRoomWallOccluders(std::vector<OccluderQuad>& out, const Vector3D& low, const Vector3D& high);

/** Is something between a and b? skip_controller: a controller whose own body doesn't count, or -1. */
bool SegmentIsOccluded(Vec3 a,
                       Vec3 b,
                       const std::vector<OccluderQuad>& quads,
                       const std::vector<BlockerGridOccluder>& grids,
                       int skip_controller);

/** 1 in the open, less in corners, behind things and where the room's centre is out of sight.
    strength: 0..1; probe_span: how close counts as close. */
float RoomOpenness(Vec3 at,
                   Vec3 room_center,
                   const std::vector<OccluderQuad>& quads,
                   const std::vector<BlockerGridOccluder>& grids,
                   float strength,
                   float probe_span,
                   int skip_controller);

} // namespace SpatialLighting

#endif
