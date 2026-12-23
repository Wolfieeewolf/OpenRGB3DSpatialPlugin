// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef BLOCKERGRIDOCCLUDER_H
#define BLOCKERGRIDOCCLUDER_H

#include "LEDPosition3D.h"

#include <cstdint>
#include <vector>

namespace SpatialLighting
{

struct Vec3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

/** Per-virtual-controller blocker occupancy for O(path) ray tests instead of per-cell AABBs. */
struct BlockerGridOccluder
{
    int controller_index = -1;
    Vector3D center_offset{};
    Vector3D world_min{};
    Vector3D world_max{};
    int width = 0;
    int height = 0;
    int depth = 0;
    std::vector<float> x_edges{};
    std::vector<float> y_edges{};
    std::vector<float> z_edges{};
    /** width * height * depth; 1 = blocked cell. */
    std::vector<uint8_t> dense_cells{};
};

void BuildBlockerGridOccluders(std::vector<BlockerGridOccluder>& out, float grid_scale_mm);

/** Exact walk through every custom controller's own blocker grid (rotation and per-cell sizes included),
    except the given controller's (-1: none). */
bool SegmentHitsBlockerGrids(Vec3 a, Vec3 b, const std::vector<BlockerGridOccluder>& grids, int skip_controller);

/** The same for the given controller only, where `a` is one of its own lights: light leaves through the
    openings its housing has. */
bool SegmentHitsOwnHousing(Vec3 a, Vec3 b, const std::vector<BlockerGridOccluder>& grids, int controller_index);

} // namespace SpatialLighting

#endif
