// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialLightingSceneProvider.h"

#include "ControllerLayout3D.h"
#include "SpatialEffect3D.h"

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
        SceneChanged();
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
