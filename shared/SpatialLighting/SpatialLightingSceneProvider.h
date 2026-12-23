// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALLIGHTINGSCENEPROVIDER_H
#define SPATIALLIGHTINGSCENEPROVIDER_H

#include <memory>
#include <unordered_set>
#include <vector>

struct ControllerTransform;

class SpatialLightingSceneProvider
{
public:
    static SpatialLightingSceneProvider* instance();

    void SetControllers(const std::vector<std::unique_ptr<ControllerTransform>>* transforms);
    const std::vector<std::unique_ptr<ControllerTransform>>* controllers() const { return controllers_; }

    /** Emitter controllers of the stack's Emitter + relay layer this frame. */
    void SetRelayEmitterControllers(std::unordered_set<int> emitter_controller_indices);
    bool isEmitterController(int controller_index) const;
    /** Call when something moved, came or went. */
    void SceneChanged() { ++scene_revision_; }
    /** Goes up with every SceneChanged: shared blocker caches rebuild at once when it moves
     *  (RoomLightScene::SharedBlockers). */
    unsigned int sceneRevision() const { return scene_revision_; }

private:
    SpatialLightingSceneProvider() = default;

    const std::vector<std::unique_ptr<ControllerTransform>>* controllers_ = nullptr;
    std::unordered_set<int> emitter_controller_indices_;

    unsigned int scene_revision_ = 1;
};

#endif
