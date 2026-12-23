// SPDX-License-Identifier: GPL-2.0-or-later

#include "RoomLightScene.h"

#include "ActionColorMath.h"
#include "ControllerLayout3D.h"
#include "DeviceLedSender.h"
#include "GridSpaceUtils.h"
#include "SpatialLighting/LightOutput.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"
#include "VirtualController3D.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>

namespace RoomLightScene
{

namespace
{

struct HashMix
{
    std::uint64_t h = 1469598103934665603ull;
    void Word(std::uint64_t v) { h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2); }
    void F(float f)
    {
        std::uint32_t u = 0;
        std::memcpy(&u, &f, sizeof(u));
        Word(u);
    }
};

} // namespace

float RayRange(float grid_scale_mm)
{
    return std::max(1e-3f, MMToGridUnits(10000.0f, grid_scale_mm));
}

void Gather(const std::vector<std::unique_ptr<ControllerTransform>>* transforms, float grid_scale_mm, Blockers& out)
{
    out.quads.clear();
    out.grids.clear();
    HashMix m;
    m.F(grid_scale_mm);
    /* Blocker grids come from the scene's own device list (the provider's); a device view
       window shows copies, with no room around them. */
    if(transforms && SpatialLightingSceneProvider::instance()->controllers() == transforms)
    {
        SpatialLighting::AppendDisplayPlaneOccluders(out.quads, grid_scale_mm);
        SpatialLighting::AppendScenePropOccluders(out.quads, grid_scale_mm);
        SpatialLighting::BuildBlockerGridOccluders(out.grids, grid_scale_mm);
    }
    m.Word(out.quads.size());
    for(const SpatialLighting::OccluderQuad& q : out.quads)
    {
        for(const SpatialLighting::Vec3& c : q.corners)
        {
            m.F(c.x);
            m.F(c.y);
            m.F(c.z);
        }
    }
    m.Word(out.grids.size());
    for(const SpatialLighting::BlockerGridOccluder& g : out.grids)
    {
        m.Word((std::uint64_t)(std::int64_t)g.controller_index);
        m.Word((std::uint64_t)g.width | ((std::uint64_t)g.height << 20) | ((std::uint64_t)g.depth << 40));
        for(float e : g.x_edges)
        {
            m.F(e);
        }
        for(float e : g.y_edges)
        {
            m.F(e);
        }
        for(float e : g.z_edges)
        {
            m.F(e);
        }
        for(std::size_t i = 0; i < g.dense_cells.size(); ++i)
        {
            if(g.dense_cells[i])
            {
                m.Word(i);
            }
        }
        if(transforms && g.controller_index >= 0 && g.controller_index < (int)transforms->size()
           && (*transforms)[(std::size_t)g.controller_index])
        {
            const Transform3D& t = (*transforms)[(std::size_t)g.controller_index]->transform;
            m.F(t.position.x); m.F(t.position.y); m.F(t.position.z);
            m.F(t.rotation.x); m.F(t.rotation.y); m.F(t.rotation.z);
            m.F(t.scale.x); m.F(t.scale.y); m.F(t.scale.z);
        }
    }
    out.signature = m.h;
}

const Blockers& SharedBlockers(const std::vector<std::unique_ptr<ControllerTransform>>* transforms,
                               float grid_scale_mm)
{
    static Blockers cached;
    static const void* cached_transforms = nullptr;
    static float cached_scale = 0.0f;
    static unsigned int cached_layout = 0;
    static unsigned int cached_scene = 0;
    static bool valid = false;
    static std::chrono::steady_clock::time_point built_at{};

    const unsigned int layout = ControllerLayout3D::LayoutRevision();
    const unsigned int scene = SpatialLightingSceneProvider::instance()->sceneRevision();
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    if(!valid || cached_transforms != transforms || cached_scale != grid_scale_mm || cached_layout != layout
       || cached_scene != scene || now - built_at >= std::chrono::milliseconds(500))
    {
        Gather(transforms, grid_scale_mm, cached);
        cached_transforms = transforms;
        cached_scale = grid_scale_mm;
        cached_layout = layout;
        cached_scene = scene;
        built_at = now;
        valid = true;
    }
    return cached;
}

RoomLight::RayTestFn OwnHousingTest(const Blockers& blockers)
{
    return [&blockers](const Vector3D& a, int owner, const Vector3D& b) {
        return SpatialLighting::SegmentHitsOwnHousing({a.x, a.y, a.z}, {b.x, b.y, b.z}, blockers.grids, owner);
    };
}

RoomLight::RayTestFn SceneTest(const Blockers& blockers)
{
    return [&blockers](const Vector3D& a, int owner, const Vector3D& b) {
        return SpatialLighting::SegmentIsOccluded({a.x, a.y, a.z}, {b.x, b.y, b.z}, blockers.quads, blockers.grids,
                                                  owner);
    };
}

bool HasHousing(const ControllerTransform* t)
{
    return t && t->virtual_controller && !t->virtual_controller->GetLightBlockers().empty();
}

/** What the LED is showing: its preview colour, or the device's own when that is unset. */
static RGBColor ShownColor(const LEDPosition3D& led)
{
    unsigned int global = 0;
    if(led.preview_color == LED_PREVIEW_UNSET && led.controller
       && DeviceLedSender::GlobalLedIndex(led.controller, led.zone_idx, led.led_idx, &global))
    {
        return led.controller->GetColor(global);
    }
    return led.preview_color;
}

static bool SameLights(const std::vector<RoomLight::Light>& a, const std::vector<RoomLight::Light>& b)
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const RoomLight::Light& l, const RoomLight::Light& r) {
        return l.key == r.key && l.owner == r.owner && l.pos.x == r.pos.x && l.pos.y == r.pos.y && l.pos.z == r.pos.z;
    });
}

void ShownLights::Update(const std::vector<std::unique_ptr<ControllerTransform>>& transforms,
                         const std::function<bool(int transform_index)>& include,
                         const Blockers& blockers,
                         float grid_scale_mm)
{
    std::vector<Vector3D> pos;
    std::vector<int> owner;  /* transform index */
    std::vector<char> housed;
    std::vector<int> led_id; /* on its transform */
    std::vector<std::array<float, 3>> shown;
    for(std::size_t ti = 0; ti < transforms.size(); ++ti)
    {
        const ControllerTransform* const t = transforms[ti].get();
        if(!t || t->hidden_by_virtual || (include && !include((int)ti)))
        {
            continue;
        }
        const char in_housing = HasHousing(t) ? 1 : 0;
        for(std::size_t li = 0; li < t->led_positions.size(); ++li)
        {
            const LEDPosition3D& led = t->led_positions[li];
            const RGBColor color = ShownColor(led);
            const float scale = LightOutput::LedScale(t, led);
            pos.push_back(led.world_position);
            owner.push_back((int)ti);
            housed.push_back(in_housing);
            led_id.push_back((int)li);
            shown.push_back({Action::colormath::Srgb8ToLinear(RGBGetRValue(color)) * scale,
                             Action::colormath::Srgb8ToLinear(RGBGetGValue(color)) * scale,
                             Action::colormath::Srgb8ToLinear(RGBGetBValue(color)) * scale});
        }
    }

    std::vector<RoomLight::Light> lights;
    std::vector<int> led_light;
    RoomLight::BuildLights(pos, owner, housed, led_id, MMToGridUnits(60.0f, grid_scale_mm), kMost, lights, led_light);

    colors_.assign(lights.size() * 4u, 0.0f);
    for(std::size_t i = 0; i < shown.size(); ++i)
    {
        float* const sum = &colors_[(std::size_t)led_light[i] * 4u];
        for(std::size_t c = 0; c < 3; ++c)
        {
            sum[c] += shown[i][c];
        }
    }

    const float range = RayRange(grid_scale_mm);
    if(shapes_revision_ > 0 && blockers_ == blockers.signature && range_ == range && SameLights(lights, lights_))
    {
        return;
    }
    std::vector<const float*> ray_maps;
    RoomLight::RayMapCache& cache = RoomLight::SharedRayMaps();
    cache.Begin(blockers.signature, range);
    cache.Ensure(lights, OwnHousingTest(blockers), SceneTest(blockers), ray_maps);
    shapes_.clear();
    shapes_.reserve(lights.size() * (std::size_t)kShapeTexels * 4u);
    for(std::size_t k = 0; k < lights.size(); ++k)
    {
        const Vector3D& p = lights[k].pos;
        shapes_.insert(shapes_.end(), {p.x, p.y, p.z, 1.0f});
        shapes_.insert(shapes_.end(), ray_maps[k], ray_maps[k] + RoomLight::kRayMapSize);
    }
    lights_ = std::move(lights);
    blockers_ = blockers.signature;
    range_ = range;
    ++shapes_revision_;
}

} // namespace RoomLightScene
