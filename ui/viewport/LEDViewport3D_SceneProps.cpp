// SPDX-License-Identifier: GPL-2.0-or-later

#include "filesystem.h"
#include "LEDViewport3D.h"
#include "SceneProp3D.h"
#include "GridSpaceUtils.h"
#include "viewport/MeshGeometry.h"
#include "viewport/MeshImport.h"
#include "viewport/ScenePropMeshCache.h"
#include "viewport/ScenePropMeshPaths.h"
#include "viewport/ViewportMath.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
void UnpackRgb(unsigned int rgb, float* r, float* g, float* b)
{
    *r = ((rgb >> 16) & 0xFF) / 255.0f;
    *g = ((rgb >> 8) & 0xFF) / 255.0f;
    *b = (rgb & 0xFF) / 255.0f;
}

/* Scale mesh-local verts so AABB fits target half-extents (grid units), centered. */
void AppendScaledMeshPosColor(std::vector<float>& out,
                              const MeshImport::TriangleMesh& mesh,
                              float hw, float hh, float hd,
                              float r, float g, float b)
{
    float sx = 0.0f, sy = 0.0f, sz = 0.0f;
    float cx = 0.0f, cy = 0.0f, cz = 0.0f;
    MeshImport::AabbExtents(mesh, &sx, &sy, &sz);
    MeshImport::AabbCenter(mesh, &cx, &cy, &cz);
    const float scale_x = (2.0f * hw) / std::max(sx, 1e-6f);
    const float scale_y = (2.0f * hh) / std::max(sy, 1e-6f);
    const float scale_z = (2.0f * hd) / std::max(sz, 1e-6f);

    constexpr size_t kMaxDrawTris = 200000;
    const size_t tri_count = mesh.triangleCount();
    const size_t step = (tri_count > kMaxDrawTris)
                            ? std::max<size_t>(1, tri_count / kMaxDrawTris)
                            : 1;

    out.reserve(out.size() + (tri_count / step) * 18);
    for(size_t t = 0; t < tri_count; t += step)
    {
        const size_t i = t * 9;
        if(i + 8 >= mesh.positions.size())
        {
            break;
        }
        for(size_t v = 0; v < 3; ++v)
        {
            const size_t vi = i + v * 3;
            const float x = (mesh.positions[vi] - cx) * scale_x;
            const float y = (mesh.positions[vi + 1] - cy) * scale_y;
            const float z = (mesh.positions[vi + 2] - cz) * scale_z;
            MeshGeometry::PushPosColor(out, x, y, z, r, g, b);
        }
    }
}

struct MeshDrawCacheEntry
{
    std::string path;
    float hw = 0.0f;
    float hh = 0.0f;
    float hd = 0.0f;
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    std::vector<float> tris;
    unsigned int version = 0; /* bumped whenever tris is rebuilt */
};

std::unordered_map<int, MeshDrawCacheEntry>& MeshDrawCache()
{
    static std::unordered_map<int, MeshDrawCacheEntry> cache;
    return cache;
}

unsigned int CachedScaledMeshVersion(int prop_id)
{
    std::unordered_map<int, MeshDrawCacheEntry>::iterator it = MeshDrawCache().find(prop_id);
    return it == MeshDrawCache().end() ? 0u : it->second.version;
}

const std::vector<float>& CachedScaledMesh(int prop_id,
                                           const std::string& path,
                                           const MeshImport::TriangleMesh& mesh,
                                           float hw, float hh, float hd,
                                           float r, float g, float b)
{
    MeshDrawCacheEntry& entry = MeshDrawCache()[prop_id];
    if(entry.path == path
       && entry.hw == hw && entry.hh == hh && entry.hd == hd
       && entry.r == r && entry.g == g && entry.b == b
       && !entry.tris.empty())
    {
        return entry.tris;
    }
    entry.path = path;
    entry.hw = hw;
    entry.hh = hh;
    entry.hd = hd;
    entry.r = r;
    entry.g = g;
    entry.b = b;
    entry.tris.clear();
    AppendScaledMeshPosColor(entry.tris, mesh, hw, hh, hd, r, g, b);
    /* One counter for all entries that never restarts: the cache is cleared on every prop
       edit, and a per-entry count starting again would match the GPU copy and skip the upload. */
    static unsigned int s_mesh_version = 0;
    entry.version = ++s_mesh_version;
    return entry.tris;
}
} // namespace

void LEDViewport3D::SetSceneProps(std::vector<std::unique_ptr<SceneProp3D>>* props)
{
    MeshDrawCache().clear();
    scene_props_ = props;
    if(!scene_props_)
    {
        selected_scene_prop_idx_ = -1;
    }
    else if(selected_scene_prop_idx_ >= (int)scene_props_->size())
    {
        selected_scene_prop_idx_ = -1;
    }
    UpdateGizmoPosition();
    update();
}

void LEDViewport3D::SelectSceneProp(int index)
{
    if(scene_props_ && index >= 0 && index < (int)scene_props_->size())
    {
        deselectRoomViewport();
        gizmo.CancelDrag();
        effect_volume_active_ = false;
        effect_volume_grid_.reset();
        selected_controller_indices.clear();
        selected_controller_idx = -1;
        selected_ref_point_idx = -1;
        selected_display_plane_idx = -1;
        selected_scene_prop_idx_ = index;
        gizmo.SetTarget((*scene_props_)[(size_t)index].get());
        gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
        UpdateGizmoPosition();
    }
    else
    {
        selected_scene_prop_idx_ = -1;
        if(selected_controller_idx < 0 && selected_ref_point_idx < 0 && selected_display_plane_idx < 0)
        {
            gizmo.SetTarget(static_cast<SceneProp3D*>(nullptr));
        }
    }
    update();
}

void LEDViewport3D::NotifyScenePropChanged()
{
    MeshDrawCache().clear();
    if(scene_props_ && selected_scene_prop_idx_ >= 0
       && selected_scene_prop_idx_ < (int)scene_props_->size())
    {
        SceneProp3D* prop = (*scene_props_)[(size_t)selected_scene_prop_idx_].get();
        if(prop)
        {
            const Transform3D& t = prop->GetTransform();
            emit ScenePropPositionChanged(selected_scene_prop_idx_,
                                          t.position.x, t.position.y, t.position.z);
            emit ScenePropRotationChanged(selected_scene_prop_idx_,
                                          t.rotation.x, t.rotation.y, t.rotation.z);
        }
    }
    UpdateGizmoPosition();
    update();
}

void LEDViewport3D::DrawSceneProps()
{
    if(!scene_props_)
    {
        return;
    }

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    /* Free the GPU buffers of models no longer in the scene. */
    for(std::map<int, ScenePropMeshGpu>::iterator it = scene_prop_mesh_gpu_.begin(); it != scene_prop_mesh_gpu_.end();)
    {
        bool alive = false;
        for(const std::unique_ptr<SceneProp3D>& p : *scene_props_)
        {
            if(p && p->GetId() == it->first && p->GetShape() == ScenePropShape::Mesh)
            {
                alive = true;
                break;
            }
        }
        if(!alive)
        {
            if(it->second.batch)
            {
                it->second.batch->Destroy();
            }
            it = scene_prop_mesh_gpu_.erase(it);
        }
        else
        {
            ++it;
        }
    }

    for(size_t i = 0; i < scene_props_->size(); ++i)
    {
        SceneProp3D* prop = (*scene_props_)[i].get();
        if(!prop || !prop->IsVisible())
        {
            continue;
        }

        const float w = MMToGridUnits(prop->GetWidthMM(), grid_scale_mm);
        const float h = MMToGridUnits(prop->GetHeightMM(), grid_scale_mm);
        const float d = MMToGridUnits(prop->GetDepthMM(), grid_scale_mm);
        if(w <= 0.0f || h <= 0.0f || d <= 0.0f)
        {
            continue;
        }

        const float hw = w * 0.5f;
        const float hh = h * 0.5f;
        const float hd = d * 0.5f;
        float solid_r, solid_g, solid_b;
        float glass_r, glass_g, glass_b;
        UnpackRgb(prop->GetColor(), &solid_r, &solid_g, &solid_b);
        UnpackRgb(prop->GetGlassColor(), &glass_r, &glass_g, &glass_b);
        const float block_r = 0.12f;
        const float block_g = 0.12f;
        const float block_b = 0.14f;
        const bool selected = ((int)i == selected_scene_prop_idx_);
        ViewportMat4 model = ViewportMath::FromTransform3D(prop->GetTransform());

        if(prop->GetShape() == ScenePropShape::Mesh)
        {
            const filesystem::path abs =
                ScenePropMeshPaths::Resolve(prop->GetMeshAsset());
            const MeshImport::TriangleMesh* mesh =
                ScenePropMeshCache::instance()->GetOrLoad(abs.string());
            if(!mesh || mesh->empty())
            {
                continue;
            }

            float r = solid_r, g = solid_g, b = solid_b;
            float alpha = selected ? 0.62f : 0.50f;
            if(prop->GetMeshBodyKind() == ScenePropFaceKind::Blocker)
            {
                r = block_r; g = block_g; b = block_b;
                alpha = selected ? 0.88f : 0.82f;
            }
            else if(prop->GetMeshBodyKind() == ScenePropFaceKind::Glass)
            {
                r = glass_r; g = glass_g; b = glass_b;
                alpha = selected ? 0.28f : 0.22f;
            }

            const std::string path = abs.string();
            const std::vector<float>& tris =
                CachedScaledMesh(prop->GetId(), path, *mesh, hw, hh, hd, r, g, b);
            std::vector<float> edges;
            const float er = selected ? 0.95f : 0.55f;
            const float eg = selected ? 0.85f : 0.55f;
            const float eb = selected ? 0.25f : 0.58f;
            MeshGeometry::AppendAxisAlignedBoxEdges(edges, -hw, -hh, -hd, hw, hh, hd, er, eg, eb);

            if(prop->GetMeshBodyKind() == ScenePropFaceKind::Glass)
            {
                glDepthMask(GL_FALSE);
            }
            if(!tris.empty())
            {
                /* Each model keeps its own GPU buffer, filled again only when its shape, size or
                   colour changes (it used to be re-sent to the GPU on every redraw). */
                ScenePropMeshGpu& gpu = scene_prop_mesh_gpu_[prop->GetId()];
                if(!gpu.batch)
                {
                    gpu.batch = std::make_unique<MeshBatch>();
                }
                const unsigned int version = CachedScaledMeshVersion(prop->GetId());
                if(!gpu.batch->IsValid() || gpu.version != version)
                {
                    gpu.batch->Upload(MeshBatch::Layout::PosColor, tris.data(), tris.size() / 6);
                    gpu.version = version;
                }
                drawUnlitBatch(*gpu.batch, MeshBatch::Primitive::Triangles, 1.0f, alpha, &model);
            }
            if(prop->GetMeshBodyKind() == ScenePropFaceKind::Glass)
            {
                glDepthMask(GL_TRUE);
            }
            scene_prop_edges_batch_.Upload(MeshBatch::Layout::PosColor, edges.data(), edges.size() / 6);
            drawUnlitBatch(scene_prop_edges_batch_, MeshBatch::Primitive::Lines,
                           selected ? 2.5f : 1.5f, selected ? 0.95f : 0.70f, &model);
            continue;
        }

        std::vector<float> solid_faces;
        std::vector<float> glass_faces;
        std::vector<float> blocker_faces;
        std::vector<float> edges;

        for(int face_i = 0; face_i < SceneProp3D::kFaceCount; ++face_i)
        {
            const ScenePropFace face = (ScenePropFace)face_i;
            Vector3D corners[4];
            SceneProp3D::FaceLocalCorners(face, hw, hh, hd, corners);

            const ScenePropFaceKind kind = prop->GetFaceKind(face);
            float r = solid_r;
            float g = solid_g;
            float b = solid_b;
            std::vector<float>* dest = &solid_faces;
            if(kind == ScenePropFaceKind::Glass)
            {
                r = glass_r;
                g = glass_g;
                b = glass_b;
                dest = &glass_faces;
            }
            else if(kind == ScenePropFaceKind::Blocker)
            {
                r = block_r;
                g = block_g;
                b = block_b;
                dest = &blocker_faces;
            }
            MeshGeometry::PushQuadAsTris(*dest,
                                        corners[0].x, corners[0].y, corners[0].z,
                                        corners[1].x, corners[1].y, corners[1].z,
                                        corners[2].x, corners[2].y, corners[2].z,
                                        corners[3].x, corners[3].y, corners[3].z,
                                        r, g, b);
        }

        const float er = selected ? 0.95f : 0.55f;
        const float eg = selected ? 0.85f : 0.55f;
        const float eb = selected ? 0.25f : 0.58f;
        MeshGeometry::AppendAxisAlignedBoxEdges(edges, -hw, -hh, -hd, hw, hh, hd, er, eg, eb);

        if(!blocker_faces.empty())
        {
            scene_prop_faces_batch_.Upload(MeshBatch::Layout::PosColor,
                                           blocker_faces.data(), blocker_faces.size() / 6);
            drawUnlitBatch(scene_prop_faces_batch_, MeshBatch::Primitive::Triangles, 1.0f,
                           selected ? 0.88f : 0.82f, &model);
        }
        if(!solid_faces.empty())
        {
            scene_prop_faces_batch_.Upload(MeshBatch::Layout::PosColor,
                                           solid_faces.data(), solid_faces.size() / 6);
            drawUnlitBatch(scene_prop_faces_batch_, MeshBatch::Primitive::Triangles, 1.0f,
                           selected ? 0.62f : 0.50f, &model);
        }
        if(!glass_faces.empty())
        {
            glDepthMask(GL_FALSE);
            scene_prop_faces_batch_.Upload(MeshBatch::Layout::PosColor,
                                           glass_faces.data(), glass_faces.size() / 6);
            drawUnlitBatch(scene_prop_faces_batch_, MeshBatch::Primitive::Triangles, 1.0f,
                           selected ? 0.28f : 0.22f, &model);
            glDepthMask(GL_TRUE);
        }

        scene_prop_edges_batch_.Upload(MeshBatch::Layout::PosColor, edges.data(), edges.size() / 6);
        drawUnlitBatch(scene_prop_edges_batch_, MeshBatch::Primitive::Lines,
                       selected ? 2.5f : 1.5f, selected ? 0.95f : 0.70f, &model);
    }
}

int LEDViewport3D::PickSceneProp(const Ray3D& ray)
{
    if(!scene_props_)
    {
        return -1;
    }

    float closest = FLT_MAX;
    int best = -1;

    for(size_t i = 0; i < scene_props_->size(); ++i)
    {
        SceneProp3D* prop = (*scene_props_)[i].get();
        if(!prop || !prop->IsVisible())
        {
            continue;
        }
        const float w = MMToGridUnits(prop->GetWidthMM(), grid_scale_mm);
        const float h = MMToGridUnits(prop->GetHeightMM(), grid_scale_mm);
        const float d = MMToGridUnits(prop->GetDepthMM(), grid_scale_mm);
        if(w <= 0.0f || h <= 0.0f || d <= 0.0f)
        {
            continue;
        }
        const float hw = w * 0.5f;
        const float hh = h * 0.5f;
        const float hd = d * 0.5f;

        Vector3D local_corners[8] = {
            {-hw, -hh, -hd}, { hw, -hh, -hd}, { hw,  hh, -hd}, {-hw,  hh, -hd},
            {-hw, -hh,  hd}, { hw, -hh,  hd}, { hw,  hh,  hd}, {-hw,  hh,  hd},
        };
        Vector3D world_min = TransformLocalToWorld(local_corners[0], prop->GetTransform());
        Vector3D world_max = world_min;
        for(int c = 1; c < 8; ++c)
        {
            Vector3D wc = TransformLocalToWorld(local_corners[c], prop->GetTransform());
            world_min.x = std::min(world_min.x, wc.x);
            world_min.y = std::min(world_min.y, wc.y);
            world_min.z = std::min(world_min.z, wc.z);
            world_max.x = std::max(world_max.x, wc.x);
            world_max.y = std::max(world_max.y, wc.y);
            world_max.z = std::max(world_max.z, wc.z);
        }

        Box3D box;
        box.min[0] = world_min.x; box.min[1] = world_min.y; box.min[2] = world_min.z;
        box.max[0] = world_max.x; box.max[1] = world_max.y; box.max[2] = world_max.z;

        float tmin = 0.0f;
        float tmax = FLT_MAX;
        bool hit = true;
        for(int axis = 0; axis < 3; ++axis)
        {
            const float o = ray.origin[axis];
            const float dir = ray.direction[axis];
            if(std::fabs(dir) < 1e-8f)
            {
                if(o < box.min[axis] || o > box.max[axis])
                {
                    hit = false;
                    break;
                }
                continue;
            }
            float t1 = (box.min[axis] - o) / dir;
            float t2 = (box.max[axis] - o) / dir;
            if(t1 > t2)
            {
                std::swap(t1, t2);
            }
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            if(tmin > tmax)
            {
                hit = false;
                break;
            }
        }
        if(hit && tmin >= 0.0f && tmin < closest)
        {
            closest = tmin;
            best = (int)i;
        }
    }
    return best;
}
