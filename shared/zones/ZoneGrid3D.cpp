// SPDX-License-Identifier: GPL-2.0-or-later

#include "ZoneGrid3D.h"

#include "SpatialEffect3D.h"
#include "ControllerLayout3D.h"
#include "VirtualController3D.h"
#include "Zone3D.h"
#include "ZoneManager3D.h"

#include <algorithm>
#include <functional>

std::unordered_set<RGBControllerInterface*> ControllersUnderVirtuals(
    const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms)
{
    std::unordered_set<RGBControllerInterface*> under;
    for(const std::unique_ptr<ControllerTransform>& transform : controller_transforms)
    {
        if(!transform || !transform->virtual_controller)
        {
            continue;
        }
        for(const GridLEDMapping& mapping : transform->virtual_controller->GetMappings())
        {
            if(mapping.controller)
            {
                under.insert(mapping.controller);
            }
        }
    }
    return under;
}

bool ZoneTargetHasController(ZoneManager3D* zone_manager, int zone_index, int controller_index)
{
    if(zone_index == -1)
    {
        return true;
    }
    if(zone_index <= kDeviceTargetBase)
    {
        return controller_index == kDeviceTargetBase - zone_index;
    }
    const Zone3D* zone = zone_manager ? zone_manager->GetZone(zone_index) : nullptr;
    if(!zone)
    {
        return false;
    }
    const std::vector<int>& controllers = zone->GetControllers();
    return std::find(controllers.begin(), controllers.end(), controller_index) != controllers.end();
}

/** Every light that is shown of the controllers `take` picks. */
static std::vector<Vector3D> ShownLights(const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                         const std::unordered_set<RGBControllerInterface*>& under_virtuals,
                                         const std::function<bool(int)>& take)
{
    std::vector<Vector3D> lights;
    for(std::size_t i = 0; i < controller_transforms.size(); i++)
    {
        ControllerTransform* transform = controller_transforms[i].get();
        if(!transform || transform->hidden_by_virtual || under_virtuals.count(transform->controller) || !take((int)i))
        {
            continue;
        }
        ControllerLayout3D::EnsureWorldPositions(transform);
        for(const LEDPosition3D& led : transform->led_positions)
        {
            lights.push_back(led.world_position);
        }
    }
    return lights;
}

static Bounds3D BoxAround(const std::vector<Vector3D>& points)
{
    Bounds3D box;
    for(const Vector3D& p : points)
    {
        box.Add(p);
    }
    return box;
}

std::unique_ptr<GridContext3D> MakeZoneGrid(ZoneManager3D* zone_manager,
                                            const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                            int zone_index,
                                            const std::unordered_set<RGBControllerInterface*>& under_virtuals,
                                            float grid_scale_mm)
{
    const Bounds3D box = BoxAround(ShownLights(controller_transforms, under_virtuals, [&](int index) {
        return ZoneTargetHasController(zone_manager, zone_index, index);
    }));
    if(!box.valid)
    {
        return nullptr;
    }
    return std::make_unique<GridContext3D>(box.lo.x, box.hi.x, box.lo.y, box.hi.y, box.lo.z, box.hi.z, grid_scale_mm);
}

std::unique_ptr<GridContext3D> MakeLayerGrid(const SpatialEffect3D& effect,
                                             ZoneManager3D* zone_manager,
                                             const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                             int zone_index,
                                             const std::unordered_set<RGBControllerInterface*>& under_virtuals,
                                             const GridContext3D& room)
{
    const bool own_box = effect.UseZoneGrid();
    if(!own_box && (zone_index == -1 || effect.GetReferenceMode() != REF_MODE_TARGET_ZONE_CENTER))
    {
        return nullptr;
    }
    std::unique_ptr<GridContext3D> target = MakeZoneGrid(zone_manager, controller_transforms, zone_index, under_virtuals,
                                                         room.grid_scale_mm);
    if(!target)
    {
        return nullptr;
    }
    std::unique_ptr<GridContext3D> grid = std::make_unique<GridContext3D>(own_box ? *target : room);
    grid->zone_centre     = target->zone_centre;
    grid->mapped_lights   = room.mapped_lights;
    grid->render_sequence = room.render_sequence;
    return grid;
}

std::unique_ptr<GridContext3D> MakeEmitterGrid(const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                               const std::unordered_set<int>& emitter_controller_indices,
                                               const std::unordered_set<RGBControllerInterface*>& under_virtuals,
                                               float grid_scale_mm)
{
    const std::vector<Vector3D> lights = ShownLights(controller_transforms, under_virtuals, [&](int index) {
        return emitter_controller_indices.count(index) > 0;
    });
    Bounds3D box = BoxAround(lights);
    if(!box.valid)
    {
        return nullptr;
    }
    box.WidenFlatSides(0.2f);
    std::unique_ptr<GridContext3D> grid = std::make_unique<GridContext3D>(box.lo.x, box.hi.x, box.lo.y, box.hi.y,
                                                                          box.lo.z, box.hi.z, grid_scale_mm);
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    for(const Vector3D& p : lights)
    {
        x += p.x;
        y += p.y;
        z += p.z;
    }
    const double count = (double)lights.size();
    grid->mapped_lights = {(float)(x / count), (float)(y / count), (float)(z / count)};
    return grid;
}
