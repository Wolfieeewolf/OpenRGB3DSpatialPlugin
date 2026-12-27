// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef ZONEGRID3D_H
#define ZONEGRID3D_H

#include <memory>
#include <unordered_set>
#include <vector>

#include "LEDPosition3D.h"

class RGBControllerInterface;
class SpatialEffect3D;
class ZoneManager3D;

struct GridContext3D;

/** The real devices that custom controllers are built from: those are shown through the custom one. */
std::unordered_set<RGBControllerInterface*> ControllersUnderVirtuals(
    const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms);

/** A layer aimed at one device has this minus the device's index as its zone. */
constexpr int kDeviceTargetBase = -1000;

/** Whether a layer aimed at `zone_index` reaches this controller: -1 is all of them, -1000 and below a
    single one, 0 and up a zone. */
bool ZoneTargetHasController(ZoneManager3D* zone_manager, int zone_index, int controller_index);

/** Up to GridContext3D::kLightSpots of these places, far apart: first the one furthest out, then always the one
 *  furthest from all before it. */
std::vector<Vector3D> SpreadOut(const std::vector<Vector3D>& lights);
/** Up to GridContext3D::kLightSpots places for GridContext3D::light_spots: of the lights a layer is aimed at. */
std::vector<Vector3D> LightSpots(ZoneManager3D* zone_manager,
                                 const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                 int zone_index,
                                 const std::unordered_set<RGBControllerInterface*>& under_virtuals);

/** The box around the lights a layer is aimed at, or null when there are none. `under_virtuals`:
    ControllersUnderVirtuals. */
std::unique_ptr<GridContext3D> MakeZoneGrid(ZoneManager3D* zone_manager,
                                            const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                            int zone_index,
                                            const std::unordered_set<RGBControllerInterface*>& under_virtuals,
                                            float grid_scale_mm);

/** The grid of its own that a layer needs: its target's box when its bounds are the target, a roomier box round
    the target's lights when they are the lights, else the room with the target's middle and lights. Null: it uses `room` as it is. */
std::unique_ptr<GridContext3D> MakeLayerGrid(const SpatialEffect3D& effect,
                                             ZoneManager3D* zone_manager,
                                             const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                             int zone_index,
                                             const std::unordered_set<RGBControllerInterface*>& under_virtuals,
                                             const GridContext3D& room);

/** The box around a relay's emitters, at least a little deep on every side: they show the stack's pattern on
    a room of their own. Null when they have no lights. */
std::unique_ptr<GridContext3D> MakeEmitterGrid(const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                               const std::unordered_set<int>& emitter_controller_indices,
                                               const std::unordered_set<RGBControllerInterface*>& under_virtuals,
                                               float grid_scale_mm);

#endif
