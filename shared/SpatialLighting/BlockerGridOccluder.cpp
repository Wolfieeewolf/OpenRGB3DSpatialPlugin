// SPDX-License-Identifier: GPL-2.0-or-later

#include "BlockerGridOccluder.h"

#include "ControllerLayout3D.h"
#include "Geometry3DUtils.h"
#include "GridSpaceUtils.h"
#include "SpatialEffect3D.h"
#include "SpatialLightingEngine.h"
#include "SpatialLightingSceneProvider.h"
#include "VirtualController3D.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace SpatialLighting
{

static constexpr float kRayEpsilon = 1e-4f;
static constexpr float kMinSegBiasFrac = 0.02f;

static Vector3D ControllerLocalCenterOffset(const ::ControllerTransform* ctrl)
{
    return ControllerLayout3D::GetLedLocalCenter(ctrl);
}

static Vec3 ControllerLocalToWorld(const ::ControllerTransform* ctrl, const Vector3D& local_pos, const Vector3D& center_offset)
{
    const Vector3D rel = {
        local_pos.x - center_offset.x,
        local_pos.y - center_offset.y,
        local_pos.z - center_offset.z,
    };
    const Vector3D world = Geometry3D::TransformLocalToWorldScaled(rel, ctrl->transform);
    return {world.x, world.y, world.z};
}

static void ExpandWorldBounds(Vector3D* world_min, Vector3D* world_max, Vec3 point)
{
    if(!world_min || !world_max)
    {
        return;
    }
    world_min->x = std::min(world_min->x, point.x);
    world_min->y = std::min(world_min->y, point.y);
    world_min->z = std::min(world_min->z, point.z);
    world_max->x = std::max(world_max->x, point.x);
    world_max->y = std::max(world_max->y, point.y);
    world_max->z = std::max(world_max->z, point.z);
}

static Vector3D WorldToControllerLocal(Vec3 world, const ::ControllerTransform* ctrl, const Vector3D& center_offset)
{
    const Vector3D world_pos = {world.x, world.y, world.z};
    const Vector3D rel = Geometry3D::TransformWorldToLocalScaled(world_pos, ctrl->transform);
    return {
        rel.x + center_offset.x,
        rel.y + center_offset.y,
        rel.z + center_offset.z,
    };
}

static void BuildAxisEdges(const VirtualController3D* layout,
                    float grid_scale_mm,
                    int axis_count,
                    float (VirtualController3D::*size_fn)(int) const,
                    std::vector<float>& out_edges)
{
    out_edges.assign(static_cast<size_t>(axis_count) + 1u, 0.0f);
    const float min_cell = MMToGridUnits(2.0f, grid_scale_mm);
    float acc = 0.0f;
    for(int index = 0; index < axis_count; ++index)
    {
        out_edges[static_cast<size_t>(index)] = acc;
        acc += std::max(min_cell, MMToGridUnits((layout->*size_fn)(index), grid_scale_mm));
    }
    out_edges[static_cast<size_t>(axis_count)] = acc;
}

static bool SegmentIntersectsAabb(Vec3 a,
                            Vec3 b,
                            float min_x,
                            float min_y,
                            float min_z,
                            float max_x,
                            float max_y,
                            float max_z)
{
    const float seg_min_x = std::min(a.x, b.x);
    const float seg_min_y = std::min(a.y, b.y);
    const float seg_min_z = std::min(a.z, b.z);
    const float seg_max_x = std::max(a.x, b.x);
    const float seg_max_y = std::max(a.y, b.y);
    const float seg_max_z = std::max(a.z, b.z);
    return seg_min_x <= max_x && seg_max_x >= min_x && seg_min_y <= max_y && seg_max_y >= min_y &&
           seg_min_z <= max_z && seg_max_z >= min_z;
}

static bool CellIsBlocked(const BlockerGridOccluder& grid, int x, int y, int z)
{
    if(x < 0 || y < 0 || z < 0 || x >= grid.width || y >= grid.height || z >= grid.depth)
    {
        return false;
    }
    const size_t index =
        static_cast<size_t>(x) + static_cast<size_t>(y) * static_cast<size_t>(grid.width) +
        static_cast<size_t>(z) * static_cast<size_t>(grid.width) * static_cast<size_t>(grid.height);
    return index < grid.dense_cells.size() && grid.dense_cells[index] != 0;
}

static int FindCellIndex(float coord, const std::vector<float>& edges)
{
    if(edges.size() < 2 || coord < edges.front() || coord >= edges.back())
    {
        return -1;
    }
    const std::vector<float>::const_iterator upper = std::upper_bound(edges.begin(), edges.end(), coord);
    const int index = static_cast<int>(upper - edges.begin()) - 1;
    if(index < 0 || index >= static_cast<int>(edges.size()) - 1)
    {
        return -1;
    }
    return index;
}

static float NextBoundaryT(float pos, float dir_component, float boundary)
{
    if(std::fabs(dir_component) < 1e-8f)
    {
        return std::numeric_limits<float>::max();
    }
    return (boundary - pos) / dir_component;
}

/** Clip the ray start + dir * t, t in [t0, t1], to an axis-aligned box (slab test).
    Returns false when the ray misses the box inside that range. */
static bool ClipRayToBox(Vec3 start, Vec3 dir, Vec3 box_min, Vec3 box_max, float& t0, float& t1)
{
    const float o[3] = {start.x, start.y, start.z};
    const float d[3] = {dir.x, dir.y, dir.z};
    const float lo[3] = {box_min.x, box_min.y, box_min.z};
    const float hi[3] = {box_max.x, box_max.y, box_max.z};
    for(int axis = 0; axis < 3; ++axis)
    {
        if(std::fabs(d[axis]) < 1e-8f)
        {
            if(o[axis] < lo[axis] || o[axis] > hi[axis])
            {
                return false;
            }
            continue;
        }
        float ta = (lo[axis] - o[axis]) / d[axis];
        float tb = (hi[axis] - o[axis]) / d[axis];
        if(ta > tb)
        {
            std::swap(ta, tb);
        }
        t0 = std::max(t0, ta);
        t1 = std::min(t1, tb);
        if(t0 >= t1)
        {
            return false;
        }
    }
    return true;
}

/* from_inside: a_world is one of this controller's own LEDs. The walk then starts right at
   the LED (no end bias, which could jump clean out of a small housing pocket) and the LED's
   own cell never blocks, so light only leaves through the openings its housing has. */
static bool SegmentHitsBlockerGrid(Vec3 a_world,
                            Vec3 b_world,
                            const BlockerGridOccluder& grid,
                            const ::ControllerTransform* ctrl,
                            bool from_inside = false)
{
    if(!ctrl || grid.dense_cells.empty() || grid.x_edges.size() < 2 || grid.y_edges.size() < 2 ||
       grid.z_edges.size() < 2)
    {
        return false;
    }

    if(!SegmentIntersectsAabb(a_world,
                             b_world,
                             grid.world_min.x,
                             grid.world_min.y,
                             grid.world_min.z,
                             grid.world_max.x,
                             grid.world_max.y,
                             grid.world_max.z))
    {
        return false;
    }

    const Vector3D local_a = WorldToControllerLocal(a_world, ctrl, grid.center_offset);
    const Vector3D local_b = WorldToControllerLocal(b_world, ctrl, grid.center_offset);
    const Vec3 seg = {local_b.x - local_a.x, local_b.y - local_a.y, local_b.z - local_a.z};
    const float seg_len = std::sqrt(seg.x * seg.x + seg.y * seg.y + seg.z * seg.z);
    if(seg_len < 1e-5f)
    {
        return false;
    }

    const Vec3 dir = {seg.x / seg_len, seg.y / seg_len, seg.z / seg_len};
    const float t_min = from_inside ? kRayEpsilon : std::max(kRayEpsilon * 4.0f, seg_len * kMinSegBiasFrac);
    const float t_max = from_inside ? seg_len - kRayEpsilon : seg_len - t_min;
    if(t_max <= t_min)
    {
        return false;
    }

    /* Walk only the part of the segment inside this controller's grid (most segments start
       outside it), and stop at the segment's end. */
    float t_start = t_min;
    float t_end = t_max;
    if(!ClipRayToBox({local_a.x, local_a.y, local_a.z}, dir,
                     {grid.x_edges.front(), grid.y_edges.front(), grid.z_edges.front()},
                     {grid.x_edges.back(), grid.y_edges.back(), grid.z_edges.back()}, t_start, t_end))
    {
        return false;
    }
    t_start += std::min(kRayEpsilon, (t_end - t_start) * 0.5f);
    float px = local_a.x + dir.x * t_start;
    float py = local_a.y + dir.y * t_start;
    float pz = local_a.z + dir.z * t_start;
    float traveled = t_start;

    int ix = FindCellIndex(px, grid.x_edges);
    int iy = FindCellIndex(py, grid.y_edges);
    int iz = FindCellIndex(pz, grid.z_edges);
    if(ix < 0 || iy < 0 || iz < 0)
    {
        return false;
    }
    const int start_x = ix;
    const int start_y = iy;
    const int start_z = iz;

    const int step_x = (dir.x > 0.0f) ? 1 : ((dir.x < 0.0f) ? -1 : 0);
    const int step_y = (dir.y > 0.0f) ? 1 : ((dir.y < 0.0f) ? -1 : 0);
    const int step_z = (dir.z > 0.0f) ? 1 : ((dir.z < 0.0f) ? -1 : 0);

    float t_x = (step_x > 0) ? NextBoundaryT(px, dir.x, grid.x_edges[static_cast<size_t>(ix + 1)])
                             : NextBoundaryT(px, dir.x, grid.x_edges[static_cast<size_t>(ix)]);
    float t_y = (step_y > 0) ? NextBoundaryT(py, dir.y, grid.y_edges[static_cast<size_t>(iy + 1)])
                             : NextBoundaryT(py, dir.y, grid.y_edges[static_cast<size_t>(iy)]);
    float t_z = (step_z > 0) ? NextBoundaryT(pz, dir.z, grid.z_edges[static_cast<size_t>(iz + 1)])
                             : NextBoundaryT(pz, dir.z, grid.z_edges[static_cast<size_t>(iz)]);

    const int max_steps = grid.width + grid.height + grid.depth + 4;
    for(int step = 0; step < max_steps; ++step)
    {
        if(CellIsBlocked(grid, ix, iy, iz)
           && !(from_inside && ix == start_x && iy == start_y && iz == start_z))
        {
            return true;
        }

        if(t_x < t_y)
        {
            if(t_x < t_z)
            {
                if(traveled + t_x > t_end)
                {
                    break;
                }
                traveled += t_x;
                px += dir.x * t_x;
                py += dir.y * t_x;
                pz += dir.z * t_x;
                ix += step_x;
                t_y -= t_x;
                t_z -= t_x;
                t_x = (step_x > 0) ? NextBoundaryT(px, dir.x, grid.x_edges[static_cast<size_t>(ix + 1)])
                                   : NextBoundaryT(px, dir.x, grid.x_edges[static_cast<size_t>(ix)]);
            }
            else
            {
                if(traveled + t_z > t_end)
                {
                    break;
                }
                traveled += t_z;
                px += dir.x * t_z;
                py += dir.y * t_z;
                pz += dir.z * t_z;
                iz += step_z;
                t_x -= t_z;
                t_y -= t_z;
                t_z = (step_z > 0) ? NextBoundaryT(pz, dir.z, grid.z_edges[static_cast<size_t>(iz + 1)])
                                   : NextBoundaryT(pz, dir.z, grid.z_edges[static_cast<size_t>(iz)]);
            }
        }
        else
        {
            if(t_y < t_z)
            {
                if(traveled + t_y > t_end)
                {
                    break;
                }
                traveled += t_y;
                px += dir.x * t_y;
                py += dir.y * t_y;
                pz += dir.z * t_y;
                iy += step_y;
                t_x -= t_y;
                t_z -= t_y;
                t_y = (step_y > 0) ? NextBoundaryT(py, dir.y, grid.y_edges[static_cast<size_t>(iy + 1)])
                                   : NextBoundaryT(py, dir.y, grid.y_edges[static_cast<size_t>(iy)]);
            }
            else
            {
                if(traveled + t_z > t_end)
                {
                    break;
                }
                traveled += t_z;
                px += dir.x * t_z;
                py += dir.y * t_z;
                pz += dir.z * t_z;
                iz += step_z;
                t_x -= t_z;
                t_y -= t_z;
                t_z = (step_z > 0) ? NextBoundaryT(pz, dir.z, grid.z_edges[static_cast<size_t>(iz + 1)])
                                   : NextBoundaryT(pz, dir.z, grid.z_edges[static_cast<size_t>(iz)]);
            }
        }

        if(ix < 0 || iy < 0 || iz < 0 || ix >= grid.width || iy >= grid.height || iz >= grid.depth)
        {
            break;
        }
    }

    return false;
}

bool SegmentHitsBlockerGrids(Vec3 a, Vec3 b, const std::vector<BlockerGridOccluder>& grids, int skip_controller)
{
    const std::vector<std::unique_ptr<::ControllerTransform>>* transforms =
        SpatialLightingSceneProvider::instance()->controllers();
    if(!transforms)
    {
        return false;
    }
    for(const BlockerGridOccluder& grid : grids)
    {
        if(grid.controller_index < 0 || grid.controller_index >= static_cast<int>(transforms->size())
           || grid.controller_index == skip_controller)
        {
            continue;
        }
        const ::ControllerTransform* ctrl = (*transforms)[static_cast<size_t>(grid.controller_index)].get();
        if(SegmentHitsBlockerGrid(a, b, grid, ctrl))
        {
            return true;
        }
    }
    return false;
}

bool SegmentHitsOwnHousing(Vec3 a, Vec3 b, const std::vector<BlockerGridOccluder>& grids, int controller_index)
{
    if(controller_index < 0)
    {
        return false;
    }
    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    const std::vector<std::unique_ptr<::ControllerTransform>>* transforms = provider->controllers();
    if(!transforms || controller_index >= static_cast<int>(transforms->size()))
    {
        return false;
    }
    const ::ControllerTransform* ctrl = (*transforms)[static_cast<size_t>(controller_index)].get();
    for(const BlockerGridOccluder& grid : grids)
    {
        if(grid.controller_index == controller_index)
        {
            return SegmentHitsBlockerGrid(a, b, grid, ctrl, true);
        }
    }
    return false;
}

static bool BuildGridForController(::ControllerTransform* ctrl, int ctrl_index, float scale_mm, BlockerGridOccluder& grid)
{
    if(!ctrl || ctrl->hidden_by_virtual || !ctrl->virtual_controller)
    {
        return false;
    }

    VirtualController3D* layout = ctrl->virtual_controller;
    const std::vector<CustomControllerLightBlocker>& blockers = layout->GetLightBlockers();
    if(blockers.empty())
    {
        return false;
    }

    if(ctrl->world_positions_dirty)
    {
        ControllerLayout3D::UpdateWorldPositions(ctrl);
    }

    grid = BlockerGridOccluder{};
    grid.controller_index = ctrl_index;
    grid.center_offset = ControllerLocalCenterOffset(ctrl);
    grid.width = layout->GetWidth();
    grid.height = layout->GetHeight();
    grid.depth = layout->GetDepth();
    BuildAxisEdges(layout, scale_mm, grid.width, &VirtualController3D::ColumnWidthMm, grid.x_edges);
    BuildAxisEdges(layout, scale_mm, grid.height, &VirtualController3D::RowHeightMm, grid.y_edges);
    BuildAxisEdges(layout, scale_mm, grid.depth, &VirtualController3D::LayerDepthMm, grid.z_edges);

    const size_t cell_count =
        static_cast<size_t>(grid.width) * static_cast<size_t>(grid.height) * static_cast<size_t>(grid.depth);
    grid.dense_cells.assign(cell_count, 0);
    for(const CustomControllerLightBlocker& blocker : blockers)
    {
        if(blocker.x < 0 || blocker.y < 0 || blocker.z < 0 || blocker.x >= grid.width || blocker.y >= grid.height ||
           blocker.z >= grid.depth)
        {
            continue;
        }
        const size_t index = static_cast<size_t>(blocker.x) +
                             static_cast<size_t>(blocker.y) * static_cast<size_t>(grid.width) +
                             static_cast<size_t>(blocker.z) * static_cast<size_t>(grid.width) *
                                 static_cast<size_t>(grid.height);
        grid.dense_cells[index] = 1;
    }

    const Vector3D local_corners[8] = {
        {0.0f, 0.0f, 0.0f},
        {grid.x_edges.back(), 0.0f, 0.0f},
        {0.0f, grid.y_edges.back(), 0.0f},
        {grid.x_edges.back(), grid.y_edges.back(), 0.0f},
        {0.0f, 0.0f, grid.z_edges.back()},
        {grid.x_edges.back(), 0.0f, grid.z_edges.back()},
        {0.0f, grid.y_edges.back(), grid.z_edges.back()},
        {grid.x_edges.back(), grid.y_edges.back(), grid.z_edges.back()},
    };
    grid.world_min = {std::numeric_limits<float>::max(),
                      std::numeric_limits<float>::max(),
                      std::numeric_limits<float>::max()};
    grid.world_max = {std::numeric_limits<float>::lowest(),
                      std::numeric_limits<float>::lowest(),
                      std::numeric_limits<float>::lowest()};
    for(const Vector3D& local_corner : local_corners)
    {
        const Vec3 world = ControllerLocalToWorld(ctrl, local_corner, grid.center_offset);
        ExpandWorldBounds(&grid.world_min, &grid.world_max, world);
    }
    return true;
}


void BuildBlockerGridOccluders(std::vector<BlockerGridOccluder>& out, float grid_scale_mm)
{
    out.clear();
    const std::vector<std::unique_ptr<::ControllerTransform>>* transforms =
        SpatialLightingSceneProvider::instance()->controllers();
    if(!transforms)
    {
        return;
    }

    const float scale_mm = SafeGridScaleMm(grid_scale_mm);
    for(size_t ctrl_index = 0; ctrl_index < transforms->size(); ++ctrl_index)
    {
        BlockerGridOccluder grid{};
        if(BuildGridForController((*transforms)[ctrl_index].get(), static_cast<int>(ctrl_index), scale_mm, grid))
        {
            out.push_back(std::move(grid));
        }
    }
}

} // namespace SpatialLighting
