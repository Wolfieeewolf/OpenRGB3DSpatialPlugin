// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALLIGHTINGSCENEPROVIDER_H
#define SPATIALLIGHTINGSCENEPROVIDER_H

#include "SpatialLighting/BlockerGridOccluder.h"
#include "SpatialLighting/OccluderSpatialIndex.h"
#include "SpatialLighting/SpatialLightingEngine.h"

#include <cstdint>
#include <memory>
#include <unordered_set>
#include <vector>

struct ControllerTransform;
struct GridContext3D;

class SpatialLightingSceneProvider
{
public:
    static SpatialLightingSceneProvider* instance();

    void SetControllers(const std::vector<std::unique_ptr<ControllerTransform>>* transforms);
    const std::vector<std::unique_ptr<ControllerTransform>>* controllers() const { return controllers_; }

    void SetShadingControllerIndex(int index) { shading_controller_index_ = index; }
    int shadingControllerIndex() const { return shading_controller_index_; }

    /** Emitter controllers of the stack's Emitter + relay layer this frame. */
    void SetRelayEmitterControllers(std::unordered_set<int> emitter_controller_indices);
    bool isEmitterController(int controller_index) const;
    /** Goes up on every InvalidateFrameOccluders (a scene edit): shared blocker caches rebuild
     *  at once when it moves (RoomLightScene::SharedBlockers). */
    unsigned int sceneRevision() const { return scene_revision_; }

    void InvalidateFrameOccluders();
    void EnsureFrameOccluders(const GridContext3D& grid, const SpatialLighting::OccluderBuildOptions& options);
    const std::vector<SpatialLighting::OccluderQuad>& frameOccluderQuads() const { return frame_occluder_quads_; }
    const std::vector<SpatialLighting::OccluderAabb>& frameOccluderAabbs() const { return frame_occluder_aabbs_; }
    const SpatialLighting::OccluderSpatialIndex& frameOccluderSpatialIndex() const { return frame_occluder_index_; }
    const std::vector<SpatialLighting::BlockerGridOccluder>& frameBlockerGrids() const { return frame_blocker_grids_; }
    const SpatialLighting::RoomBlockerField& frameRoomBlockerField() const { return frame_room_blocker_field_; }

private:
    SpatialLightingSceneProvider() = default;

    const std::vector<std::unique_ptr<ControllerTransform>>* controllers_ = nullptr;
    int shading_controller_index_ = -1;

    std::unordered_set<int> emitter_controller_indices_;

    bool frame_occluders_valid_ = false;
    unsigned int scene_revision_ = 1;
    SpatialLighting::OccluderBuildOptions frame_occluder_options_{};
    std::vector<SpatialLighting::OccluderQuad> frame_occluder_quads_;
    std::vector<SpatialLighting::OccluderAabb> frame_occluder_aabbs_;
    SpatialLighting::OccluderSpatialIndex frame_occluder_index_;
    std::vector<SpatialLighting::BlockerGridOccluder> frame_blocker_grids_;
    SpatialLighting::RoomBlockerField frame_room_blocker_field_;

};

#endif
