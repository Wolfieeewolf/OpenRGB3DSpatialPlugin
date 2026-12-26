// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCENEPROPMESHCACHE_H
#define SCENEPROPMESHCACHE_H

#include "MeshImport.h"

#include <string>
#include <unordered_map>

/** Imported models, read once. Window thread only. */
class ScenePropMeshCache
{
public:
    static ScenePropMeshCache* instance()
    {
        static ScenePropMeshCache inst;
        return &inst;
    }

    /** Null when the model can't be read; that is remembered too, as this is asked every frame. */
    const MeshImport::TriangleMesh* GetOrLoad(const std::string& path)
    {
        std::unordered_map<std::string, MeshImport::TriangleMesh>::iterator it = cache_.find(path);
        if(it == cache_.end())
        {
            MeshImport::TriangleMesh mesh;
            if(!path.empty())
            {
                MeshImport::LoadTriangleMesh(path, &mesh);
            }
            it = cache_.emplace(path, std::move(mesh)).first;
        }
        return it->second.empty() ? nullptr : &it->second;
    }

    void Put(const std::string& path, MeshImport::TriangleMesh mesh)
    {
        cache_[path] = std::move(mesh);
    }

private:
    ScenePropMeshCache() = default;

    std::unordered_map<std::string, MeshImport::TriangleMesh> cache_;
};

#endif
