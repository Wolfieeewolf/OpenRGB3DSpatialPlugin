// SPDX-License-Identifier: GPL-2.0-or-later

#include "ZoneGrid3D.h"

#include "SpatialEffect3D.h"
#include "ControllerLayout3D.h"
#include "GridSpaceUtils.h"
#include "VirtualController3D.h"
#include "Zone3D.h"
#include "ZoneManager3D.h"

#include <algorithm>
#include <functional>
#include <limits>
#include <utility>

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

/** The controllers `take` picks whose lights are shown. */
static std::vector<const ControllerTransform*> ShownDevices(const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                         const std::unordered_set<RGBControllerInterface*>& under_virtuals,
                                         const std::function<bool(int)>& take)
{
    std::vector<const ControllerTransform*> devices;
    for(std::size_t i = 0; i < controller_transforms.size(); i++)
    {
        ControllerTransform* transform = controller_transforms[i].get();
        if(!transform || transform->hidden_by_virtual || under_virtuals.count(transform->controller) || !take((int)i))
        {
            continue;
        }
        ControllerLayout3D::EnsureWorldPositions(transform);
        devices.push_back(transform);
    }
    return devices;
}

static std::vector<Vector3D> LightsOf(const std::vector<const ControllerTransform*>& devices)
{
    std::vector<Vector3D> lights;
    for(const ControllerTransform* device : devices)
    {
        for(const LEDPosition3D& led : device->led_positions)
        {
            lights.push_back(led.world_position);
        }
    }
    return lights;
}

/** GridContext3D::light_fineness: how many of the usual light fit along the box. */
static float FinenessOf(const std::vector<const ControllerTransform*>& devices, float longest)
{
    constexpr float kPlenty = 16.0f;
    constexpr float kLeast  = 0.4f;
    std::vector<std::pair<float, std::size_t>> gaps; /* and how many lights have it */
    std::size_t lights = 0;
    for(const ControllerTransform* device : devices)
    {
        gaps.push_back({device->light_gap > 0.0f ? device->light_gap : longest, device->led_positions.size()});
        lights += device->led_positions.size();
    }
    std::sort(gaps.begin(), gaps.end());
    std::size_t seen = 0;
    for(const std::pair<float, std::size_t>& gap : gaps)
    {
        seen += gap.second;
        if(seen * 2u >= lights && lights > 0)
        {
            return std::clamp(longest / (gap.first * kPlenty), kLeast, 1.0f);
        }
    }
    return 1.0f;
}

std::vector<Vector3D> SpreadOut(const std::vector<Vector3D>& lights)
{
    constexpr std::size_t kMostLooked = 1024;
    constexpr float kSamePlace = 0.01f;
    const std::size_t step = lights.size() / kMostLooked + 1;
    std::vector<Vector3D> looked;
    Vector3D middle{};
    for(std::size_t i = 0; i < lights.size(); i += step)
    {
        looked.push_back(lights[i]);
        middle.x += lights[i].x;
        middle.y += lights[i].y;
        middle.z += lights[i].z;
    }
    std::vector<std::size_t> picked;
    if(looked.empty())
    {
        return {};
    }
    const float share = 1.0f / (float)looked.size();
    Vector3D from{middle.x * share, middle.y * share, middle.z * share};
    std::vector<float> away(looked.size(), std::numeric_limits<float>::max());
    bool first = true;
    while(picked.size() < GridContext3D::kLightSpots)
    {
        std::size_t furthest = 0;
        for(std::size_t i = 0; i < looked.size(); ++i)
        {
            const float dx = looked[i].x - from.x;
            const float dy = looked[i].y - from.y;
            const float dz = looked[i].z - from.z;
            away[i] = std::min(away[i], dx * dx + dy * dy + dz * dz);
            furthest = away[i] > away[furthest] ? i : furthest;
        }
        if(!first && away[furthest] < kSamePlace)
        {
            break;
        }
        from = looked[furthest];
        picked.push_back(furthest);
        if(first)
        {
            std::fill(away.begin(), away.end(), std::numeric_limits<float>::max());
            first = false;
        }
    }
    /* In the order of the lights, so a look can go along a strip and on to the next device. */
    std::sort(picked.begin(), picked.end());
    std::vector<Vector3D> spots;
    for(std::size_t i : picked)
    {
        spots.push_back(looked[i]);
    }
    return spots;
}

std::vector<Vector3D> LightSpots(ZoneManager3D* zone_manager,
                                 const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                 int zone_index,
                                 const std::unordered_set<RGBControllerInterface*>& under_virtuals)
{
    return SpreadOut(LightsOf(ShownDevices(controller_transforms, under_virtuals, [&](int index) {
        return ZoneTargetHasController(zone_manager, zone_index, index);
    })));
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
    const std::vector<const ControllerTransform*> devices = ShownDevices(controller_transforms, under_virtuals, [&](int index) {
        return ZoneTargetHasController(zone_manager, zone_index, index);
    });
    const std::vector<Vector3D> lights = LightsOf(devices);
    const Bounds3D box = BoxAround(lights);
    if(!box.valid)
    {
        return nullptr;
    }
    std::unique_ptr<GridContext3D> grid = std::make_unique<GridContext3D>(box.lo.x, box.hi.x, box.lo.y, box.hi.y,
                                                                          box.lo.z, box.hi.z, grid_scale_mm);
    grid->light_spots    = SpreadOut(lights);
    grid->light_fineness = FinenessOf(devices, grid->Longest());
    return grid;
}

/** One side of the box round lights: some air at both ends, at least `least` long, and inside the room. */
static void FitSide(float& low, float& high, float air, float least, float room_low, float room_high)
{
    const float light_low  = low;
    const float light_high = high;
    const float grow = std::max(air, (least - (high - low)) * 0.5f);
    low -= grow;
    high += grow;
    /* Against a wall it grows into the room only. */
    const float shift = std::max(0.0f, room_low - low) - std::max(0.0f, high - room_high);
    low  = std::min(light_low, std::max(room_low, low + shift));
    high = std::max(light_high, std::min(room_high, high + shift));
}

/** The box effects fill to suit the lights: thin rows of lights still get a box things can move about in. */
static GridContext3D FitToLights(const GridContext3D& lights, const GridContext3D& room)
{
    constexpr float kAir        = 0.05f; /* of the longest side */
    constexpr float kThinnest   = 0.3f;
    constexpr float kSmallestMm = 300.0f;
    const float longest = std::max({lights.width, lights.height, lights.depth, MMToGridUnits(kSmallestMm, room.grid_scale_mm)});
    GridContext3D box = lights;
    FitSide(box.min_x, box.max_x, longest * kAir, longest * kThinnest, room.min_x, room.max_x);
    FitSide(box.min_y, box.max_y, longest * kAir, longest * kThinnest, room.min_y, room.max_y);
    FitSide(box.min_z, box.max_z, longest * kAir, longest * kThinnest, room.min_z, room.max_z);
    return GridContext3D(box.min_x, box.max_x, box.min_y, box.max_y, box.min_z, box.max_z, room.grid_scale_mm);
}

std::unique_ptr<GridContext3D> MakeLayerGrid(const SpatialEffect3D& effect,
                                             ZoneManager3D* zone_manager,
                                             const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                             int zone_index,
                                             const std::unordered_set<RGBControllerInterface*>& under_virtuals,
                                             const GridContext3D& room)
{
    const bool own_box = effect.UseZoneGrid();
    const bool fitted  = effect.UseLightsGrid();
    if(!own_box && !fitted && zone_index == -1)
    {
        return nullptr;
    }
    std::unique_ptr<GridContext3D> target = MakeZoneGrid(zone_manager, controller_transforms, zone_index, under_virtuals,
                                                         room.grid_scale_mm);
    if(!target)
    {
        return nullptr;
    }
    std::unique_ptr<GridContext3D> grid = std::make_unique<GridContext3D>(fitted    ? FitToLights(*target, room)
                                                                          : own_box ? *target
                                                                                    : room);
    grid->zone_centre     = target->zone_centre;
    grid->room_centre     = room.room_centre;
    grid->mapped_lights   = room.mapped_lights;
    grid->light_spots     = target->light_spots;
    grid->light_fineness  = target->light_fineness;
    grid->render_sequence = room.render_sequence;
    return grid;
}

std::unique_ptr<GridContext3D> MakeEmitterGrid(const std::vector<std::unique_ptr<ControllerTransform>>& controller_transforms,
                                               const std::unordered_set<int>& emitter_controller_indices,
                                               const std::unordered_set<RGBControllerInterface*>& under_virtuals,
                                               float grid_scale_mm)
{
    const std::vector<const ControllerTransform*> devices = ShownDevices(controller_transforms, under_virtuals, [&](int index) {
        return emitter_controller_indices.count(index) > 0;
    });
    const std::vector<Vector3D> lights = LightsOf(devices);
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
    grid->light_spots    = SpreadOut(lights);
    grid->light_fineness = FinenessOf(devices, grid->Longest());
    return grid;
}
