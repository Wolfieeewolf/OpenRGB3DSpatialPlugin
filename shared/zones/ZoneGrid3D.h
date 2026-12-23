// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef ZONEGRID3D_H
#define ZONEGRID3D_H

// Zone grid: AABB for the effect target (zone/controller), alongside room/world grids (GridSpaceUtils + GridContext3D).

#include <memory>
#include <unordered_set>
#include <vector>

#include "LEDPosition3D.h"

class RGBControllerInterface;
class ZoneManager3D;

struct GridContext3D;

/** The real devices that custom controllers are built from: those are shown through the custom one. */
std::unordered_set<RGBControllerInterface*> ControllersUnderVirtuals(
    const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms);

bool TryMakeZoneGridContextPair(ZoneManager3D* zone_manager,
                                const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                int zone_index,
                                const std::unordered_set<RGBControllerInterface*>* skip_physical_controllers,
                                bool skip_hidden_by_virtual,
                                float room_grid_scale_mm,
                                float world_grid_scale_mm,
                                std::unique_ptr<GridContext3D>& out_room_grid,
                                std::unique_ptr<GridContext3D>& out_world_grid);

bool TryComputeZoneLedCentroid(ZoneManager3D* zone_manager,
                               const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                               int zone_index,
                               const std::unordered_set<RGBControllerInterface*>* skip_physical_controllers,
                               bool skip_hidden_by_virtual,
                               bool room_aligned,
                               Vector3D* out_centroid);

bool TryComputeZoneAnchorCenter(ZoneManager3D* zone_manager,
                                const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                int zone_index,
                                const std::unordered_set<RGBControllerInterface*>* skip_physical_controllers,
                                bool skip_hidden_by_virtual,
                                bool room_aligned,
                                Vector3D* out_center);

#endif
