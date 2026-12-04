// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialLightingSceneProvider.h"

#include "ControllerLayout3D.h"
#include "SpatialEffect3D.h"
#include "SpatialLighting/BlockerGridOccluder.h"

SpatialLightingSceneProvider* SpatialLightingSceneProvider::instance()
{
    static SpatialLightingSceneProvider inst;
    return &inst;
}

void SpatialLightingSceneProvider::SetControllers(
    const std::vector<std::unique_ptr<ControllerTransform>>* transforms)
{
    if(controllers_ != transforms)
    {
        controllers_ = transforms;
        InvalidateFrameOccluders();
    }
}

void SpatialLightingSceneProvider::SetRelayEmitterControllers(std::unordered_set<int> emitter_controller_indices)
{
    emitter_controller_indices_ = std::move(emitter_controller_indices);
}

bool SpatialLightingSceneProvider::isEmitterController(int controller_index) const
{
    return emitter_controller_indices_.find(controller_index) != emitter_controller_indices_.end();
}

void SpatialLightingSceneProvider::InvalidateFrameOccluders()
{
    ++scene_revision_;
    frame_occluders_valid_ = false;
    frame_occluder_index_.Clear();
    frame_blocker_grids_.clear();
    frame_room_blocker_field_ = SpatialLighting::RoomBlockerField{};
}

void SpatialLightingSceneProvider::EnsureFrameOccluders(const GridContext3D& grid,
                                                        const SpatialLighting::OccluderBuildOptions& options)
{
    if(frame_occluders_valid_ && frame_occluder_options_.display_planes == options.display_planes &&
       frame_occluder_options_.scene_props == options.scene_props &&
       frame_occluder_options_.room_walls == options.room_walls &&
       frame_occluder_options_.controllers == options.controllers &&
       frame_occluder_options_.light_blockers == options.light_blockers)
    {
        return;
    }

    frame_occluder_quads_.clear();
    frame_occluder_aabbs_.clear();
    frame_occluder_index_.Clear();
    frame_blocker_grids_.clear();
    frame_room_blocker_field_ = SpatialLighting::RoomBlockerField{};
    SpatialLighting::BuildSpatialOccluders(frame_occluder_quads_, frame_occluder_aabbs_, grid, options);
    if(options.light_blockers)
    {
        SpatialLighting::BuildBlockerGridOccluders(frame_blocker_grids_, grid.grid_scale_mm);
        SpatialLighting::BuildRoomBlockerField(frame_room_blocker_field_, grid.grid_scale_mm, &grid);
    }
    SpatialLighting::BuildOccluderAabbSpatialIndex(frame_occluder_aabbs_, grid, frame_occluder_index_);
    frame_occluder_options_ = options;
    frame_occluders_valid_ = true;
}

