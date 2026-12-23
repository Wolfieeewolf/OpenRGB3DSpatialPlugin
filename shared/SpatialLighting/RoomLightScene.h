// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

/* The room as the light engine (RoomLight) sees it: which LEDs make which lights, and what
   blocks light. One place, used by the Real light overlay and Emitter + relay alike, so both
   always agree. Blockers always count: display planes, props and every custom controller's
   light blocker cells (a device's own cells shape its light; other devices' cells cast
   shadows). */

#include "RoomLight.h"
#include "SpatialLighting/BlockerGridOccluder.h"
#include "SpatialLighting/SpatialLightingEngine.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

struct ControllerTransform;

namespace RoomLightScene
{

/** How far ray maps reach (10 m, the longest light reach any setting allows). */
float RayRange(float grid_scale_mm);

/** What blocks light in the room, plus a signature that changes whenever any of it moves. */
struct Blockers
{
    std::vector<SpatialLighting::OccluderQuad> quads;
    std::vector<SpatialLighting::BlockerGridOccluder> grids;
    std::uint64_t signature = 0;
};

/** Gather the room's blockers for these transforms (the scene's own list). */
void Gather(const std::vector<std::unique_ptr<ControllerTransform>>* transforms, float grid_scale_mm, Blockers& out);

/** The same, shared by the relay and the Real light overlay and rebuilt only when needed: at
 *  once when an LED layout or the scene changed (ControllerLayout3D::LayoutRevision, provider
 *  sceneRevision), otherwise at most every 500 ms so edits nothing reports still show.
 *  Gathering every frame rebuilt every blocker grid and re-hashed it. Window thread only; the
 *  reference stays valid until the next call. */
const Blockers& SharedBlockers(const std::vector<std::unique_ptr<ControllerTransform>>* transforms,
                               float grid_scale_mm);

/** Ray tests for RoomLight::RayMapCache over these blockers. */
RoomLight::RayTestFn OwnHousingTest(const Blockers& blockers);
RoomLight::RayTestFn SceneTest(const Blockers& blockers);

/** True for a device whose own light blocker cells shape its light (its LEDs stay single). */
bool HasHousing(const ControllerTransform* t);

/** The lights that LEDs make right now, laid out for resources/shaders/room_light.glsl. LEDs within
 *  about 6 cm on one device are one light. Window thread only. */
class ShownLights
{
public:
    static constexpr int kMost = 768;
    /** One row of a texture: where the light is, then its ray map, four rays to a texel. */
    static constexpr int kShapeTexels = 1 + RoomLight::kRayMapSize / 4;

    /** Take what the LEDs of these transforms show, whatever drives them. */
    void Update(const std::vector<std::unique_ptr<ControllerTransform>>& transforms,
                const std::function<bool(int transform_index)>& include,
                const Blockers& blockers,
                float grid_scale_mm);

    int Count() const { return (int)lights_.size(); }
    /** Count() rows; the revision changes when they do. */
    const std::vector<float>& Shapes() const { return shapes_; }
    unsigned int ShapesRevision() const { return shapes_revision_; }
    /** One texel for each light: linear colour, by how bright its LEDs really are. */
    const std::vector<float>& Colors() const { return colors_; }

private:
    std::vector<RoomLight::Light> lights_;
    std::uint64_t                 blockers_ = 0;
    float                         range_ = 0.0f;
    std::vector<float>            shapes_;
    unsigned int                  shapes_revision_ = 0;
    std::vector<float>            colors_;
};

} // namespace RoomLightScene
