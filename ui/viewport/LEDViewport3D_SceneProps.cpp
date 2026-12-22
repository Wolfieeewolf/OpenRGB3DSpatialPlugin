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
#include <vector>

using Shape = ViewportRenderer::Shape;
using Style = ViewportRenderer::Style;

static void UnpackRgb(unsigned int rgb, float* r, float* g, float* b)
{
    *r = ((rgb >> 16) & 0xFF) / 255.0f;
    *g = ((rgb >> 8) & 0xFF) / 255.0f;
    *b = (rgb & 0xFF) / 255.0f;
}

void LEDViewport3D::SetSceneProps(std::vector<std::unique_ptr<SceneProp3D>>* props)
{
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

    /* Drop models no longer in the scene. */
    for(std::map<int, ScenePropMesh>::iterator it = scene_prop_meshes_.begin(); it != scene_prop_meshes_.end();)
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
            it = scene_prop_meshes_.erase(it);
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
        const float edge_alpha = selected ? 0.95f : 0.70f;
        const float edge_width = selected ? 2.5f : 1.0f;
        const ViewportMat4 model = ViewportMath::FromTransform3D(prop->GetTransform());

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

            std::vector<float> edges;
            const float er = selected ? 0.95f : 0.55f;
            const float eg = selected ? 0.85f : 0.55f;
            const float eb = selected ? 0.25f : 0.58f;
            MeshGeometry::AppendAxisAlignedBoxEdges(edges, -hw, -hh, -hd, hw, hh, hd, er, eg, eb);

            /* On the GPU as a 1 x 1 x 1 model: size and place are in the matrix, so it is only sent again
               for another model or colour. */
            ScenePropMesh& kept = scene_prop_meshes_[prop->GetId()];
            const unsigned int color = ((unsigned int)(r * 255.0f) << 16) | ((unsigned int)(g * 255.0f) << 8)
                                       | (unsigned int)(b * 255.0f);
            if(!kept.mesh.IsValid() || kept.source != mesh->positions.data() || kept.color != color)
            {
                std::vector<float> tris;
                MeshImport::AppendUnitTriangles(*mesh, tris, r, g, b);
                renderer_.Upload(kept.mesh, Shape::Triangles, tris);
                kept.source = mesh->positions.data();
                kept.color = color;
            }
            const ViewportMat4 sized = ViewportMath::Multiply(model, ViewportMath::Scale(w, h, d));
            const bool glass = prop->GetMeshBodyKind() == ScenePropFaceKind::Glass;
            renderer_.Draw(kept.mesh, {glass ? Style::SeeThrough : Style::Solid, alpha, 1.0f, &sized});
            renderer_.Draw(Shape::Lines, edges, {Style::Solid, edge_alpha, edge_width, &model});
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

        renderer_.Draw(Shape::Triangles, blocker_faces, {Style::Solid, selected ? 0.88f : 0.82f, 1.0f, &model});
        renderer_.Draw(Shape::Triangles, solid_faces, {Style::Solid, selected ? 0.62f : 0.50f, 1.0f, &model});
        renderer_.Draw(Shape::Triangles, glass_faces, {Style::SeeThrough, selected ? 0.28f : 0.22f, 1.0f, &model});
        renderer_.Draw(Shape::Lines, edges, {Style::Solid, edge_alpha, edge_width, &model});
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
