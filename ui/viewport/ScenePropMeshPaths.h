// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCENEPROPMESHPATHS_H
#define SCENEPROPMESHPATHS_H

#include "OpenRGB3DSpatialPlugin.h"
#include "PluginSettingsPaths.h"

namespace ScenePropMeshPaths
{
/** The file of an imported model, named as in the layout. Empty when it isn't in the meshes folder. */
inline filesystem::path Resolve(const std::string& asset)
{
    const filesystem::path root = PluginSettingsPaths::MeshesDir(OpenRGB3DSpatialPlugin::APIPointer);
    const filesystem::path path = root / FilePaths::FromUtf8(asset);
    return !asset.empty() && FilePaths::StaysUnder(root, path) ? path : filesystem::path();
}
}

#endif
