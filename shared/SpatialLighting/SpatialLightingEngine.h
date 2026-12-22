// SPDX-License-Identifier: GPL-2.0-or-later
// Per-LED spatial lighting: emissive sources, direct light with occlusion, ambient AO.

#ifndef SPATIALLIGHTINGENGINE_H
#define SPATIALLIGHTINGENGINE_H

#include "RGBController.h"
#include "LEDPosition3D.h"

#include <cstdint>
#include <vector>

namespace SpatialLighting
{
class OccluderSpatialIndex;
}

struct GridContext3D;

#include "SpatialLighting/BlockerGridOccluder.h"

namespace SpatialLighting
{

struct Vec3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

/** Thin quad occluder (display plane, controller face, etc.) in room grid units. */
struct OccluderQuad
{
    Vec3 corners[4]{};
    Vec3 normal{};
    bool double_sided = true;
    /** Controller index in layout list, or -1 for planes / room walls. */
    int controller_index = -1;
};

/** Axis-aligned blocker volume in room/world grid units (fast ray tests). */
struct OccluderAabb
{
    Vec3 min{};
    Vec3 max{};
    int controller_index = -1;
};

struct OccluderBuildOptions
{
    bool display_planes = true;
    bool scene_props = true;
    bool room_walls = false;
    bool controllers = true;
    /** Custom-controller light blocker cells (independent of full controller body occlusion). */
    bool light_blockers = false;
};

/** Build occluders from visible display planes (room grid units). */
void AppendDisplayPlaneOccluders(std::vector<OccluderQuad>& out, float grid_scale_mm);

/** Solid/Blocker faces of visible scene props (Glass skipped). */
void AppendScenePropOccluders(std::vector<OccluderQuad>& out, float grid_scale_mm);

void AppendRoomWallOccluders(std::vector<OccluderQuad>& out,
                             float min_x,
                             float min_y,
                             float min_z,
                             float max_x,
                             float max_y,
                             float max_z);

void AppendControllerOccluders(std::vector<OccluderAabb>& out, float grid_scale_mm);

void BuildSpatialOccluders(std::vector<OccluderQuad>& out,
                           std::vector<OccluderAabb>& aabbs,
                           const GridContext3D& grid,
                           const OccluderBuildOptions& options);

/** Same, ignoring one controller's own body (the lit LED's housing). Thread-safe: does not
    read the global shading controller. */
float ComputeRoomAmbientShadeFactorSkip(float room_x,
                                        float room_y,
                                        float room_z,
                                        float room_center_x,
                                        float room_center_y,
                                        float room_center_z,
                                        const std::vector<OccluderAabb>& aabbs,
                                        const std::vector<OccluderQuad>& quads,
                                        const std::vector<BlockerGridOccluder>& blocker_grids,
                                        float ao_strength_norm,
                                        float probe_span,
                                        const OccluderSpatialIndex* aabb_index,
                                        const RoomBlockerField* room_blocker_field,
                                        int skip_controller,
                                        bool centre_shade_follows_strength = false);

void BuildOccluderAabbSpatialIndex(const std::vector<OccluderAabb>& aabbs,
                                   const GridContext3D& grid,
                                   OccluderSpatialIndex& out_index);

/** Same, ignoring two controllers' own bodies (e.g. the light's and the lit LED's housings). */
bool SegmentIsOccludedSkip2(float ax,
                            float ay,
                            float az,
                            float bx,
                            float by,
                            float bz,
                            const std::vector<OccluderAabb>& aabbs,
                            const std::vector<OccluderQuad>& quads,
                            const std::vector<BlockerGridOccluder>& blocker_grids,
                            const RoomBlockerField* room_blocker_field,
                            const OccluderSpatialIndex* aabb_index,
                            int skip_controller_a,
                            int skip_controller_b,
                            bool exact_blocker_cells = false);

} // namespace SpatialLighting

#endif
