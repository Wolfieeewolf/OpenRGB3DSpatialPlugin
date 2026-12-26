// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialLightingEngine.h"

#include "DisplayPlaneManager.h"
#include "DisplayPlane3D.h"
#include "ScenePropManager.h"
#include "SceneProp3D.h"
#include "viewport/ScenePropMeshCache.h"
#include "viewport/ScenePropMeshPaths.h"
#include "Geometry3DUtils.h"
#include "GridSpaceUtils.h"
#include "LEDPosition3D.h"
#include "filesystem.h"

#include <algorithm>
#include <cmath>

namespace SpatialLighting
{

static constexpr float kRayEpsilon = 1e-4f;
static constexpr float kMinSegBiasFrac = 0.02f;

static Vec3 Add(Vec3 a, Vec3 b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

static Vec3 Sub(Vec3 a, Vec3 b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

static Vec3 Scale(Vec3 v, float s)
{
    return {v.x * s, v.y * s, v.z * s};
}

static float Len(Vec3 v)
{
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

static float Dot(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static Vec3 ToVec3(const Vector3D& v)
{
    return {v.x, v.y, v.z};
}

static bool SegmentHitsFiniteQuad(Vec3 a, Vec3 dir, float t_min, float t_max, const OccluderQuad& quad)
{
    const Vec3 u_axis = Sub(quad.corners[1], quad.corners[0]);
    const Vec3 v_axis = Sub(quad.corners[3], quad.corners[0]);
    Vec3 normal = {
        u_axis.y * v_axis.z - u_axis.z * v_axis.y,
        u_axis.z * v_axis.x - u_axis.x * v_axis.z,
        u_axis.x * v_axis.y - u_axis.y * v_axis.x,
    };
    const float normal_len = Len(normal);
    if(normal_len < 1e-8f)
    {
        return false;
    }
    normal = Scale(normal, 1.0f / normal_len);

    const float denom = Dot(dir, normal);
    if(std::fabs(denom) < 1e-8f)
    {
        return false;
    }

    const float t_plane = Dot(Sub(quad.corners[0], a), normal) / denom;
    if(t_plane < t_min || t_plane > t_max)
    {
        return false;
    }

    const Vec3 hit = Add(a, Scale(dir, t_plane));
    const Vec3 rel = Sub(hit, quad.corners[0]);
    const float uu = Dot(u_axis, u_axis);
    const float vv = Dot(v_axis, v_axis);
    if(uu < 1e-10f || vv < 1e-10f)
    {
        return false;
    }
    const float u = Dot(rel, u_axis) / uu;
    const float v = Dot(rel, v_axis) / vv;
    constexpr float kPad = 0.02f;
    return u >= -kPad && u <= 1.0f + kPad && v >= -kPad && v <= 1.0f + kPad;
}

bool SegmentIsOccluded(Vec3 a,
                       Vec3 b,
                       const std::vector<OccluderQuad>& quads,
                       const std::vector<BlockerGridOccluder>& grids,
                       int skip_controller)
{
    if(SegmentHitsBlockerGrids(a, b, grids, skip_controller))
    {
        return true;
    }
    const Vec3 seg = Sub(b, a);
    const float seg_len = Len(seg);
    if(seg_len < 1e-5f)
    {
        return false;
    }
    const Vec3 dir = Scale(seg, 1.0f / seg_len);
    const float t_min = std::max(kRayEpsilon * 4.0f, seg_len * kMinSegBiasFrac);
    const float t_max = seg_len - t_min;
    if(t_max <= t_min)
    {
        return false;
    }
    return std::any_of(quads.begin(), quads.end(), [&](const OccluderQuad& quad) {
        return SegmentHitsFiniteQuad(a, dir, t_min, t_max, quad);
    });
}

float RoomOpenness(Vec3 at,
                   Vec3 room_center,
                   const std::vector<OccluderQuad>& quads,
                   const std::vector<BlockerGridOccluder>& grids,
                   float strength,
                   float probe_span,
                   int skip_controller)
{
    constexpr float kHiddenFromCentre = 0.18f;
    static const Vec3 kDirs[6] = {
        {1.0f, 0.0f, 0.0f},  {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
        {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f},  {0.0f, 0.0f, -1.0f},
    };
    const float amount = std::clamp(strength, 0.0f, 1.0f);
    const float span = std::max(probe_span, 0.15f);
    int blocked = 0;
    for(const Vec3& dir : kDirs)
    {
        blocked += SegmentIsOccluded(at, Add(at, Scale(dir, span)), quads, grids, skip_controller) ? 1 : 0;
    }
    float open = 1.0f - amount * (float)blocked / 6.0f;
    if(SegmentIsOccluded(at, room_center, quads, grids, skip_controller))
    {
        open *= 1.0f - amount * (1.0f - kHiddenFromCentre);
    }
    return open;
}

/** One wall: across room axis `axis`, 0 to 2. */
static OccluderQuad WallQuad(const Vector3D& low, const Vector3D& high, int axis, bool far_side)
{
    const float lo[3] = {low.x, low.y, low.z};
    const float hi[3] = {high.x, high.y, high.z};
    const int u = (axis + 1) % 3;
    const int v = (axis + 2) % 3;
    OccluderQuad quad;
    for(int i = 0; i < 4; ++i)
    {
        float p[3];
        p[axis] = far_side ? hi[axis] : lo[axis];
        p[u]    = (i == 1 || i == 2) ? hi[u] : lo[u];
        p[v]    = i >= 2 ? hi[v] : lo[v];
        quad.corners[i] = {p[0], p[1], p[2]};
    }
    return quad;
}

void AppendRoomWallOccluders(std::vector<OccluderQuad>& out, const Vector3D& low, const Vector3D& high)
{
    for(int axis = 0; axis < 3; ++axis)
    {
        out.push_back(WallQuad(low, high, axis, false));
        out.push_back(WallQuad(low, high, axis, true));
    }
}

static OccluderQuad PlacedQuad(const Vector3D (&local)[4], const Transform3D& transform,
                               Vector3D (*to_world)(const Vector3D&, const Transform3D&))
{
    OccluderQuad quad;
    for(int i = 0; i < 4; ++i)
    {
        quad.corners[i] = ToVec3(to_world(local[i], transform));
    }
    return quad;
}

void AppendDisplayPlaneOccluders(std::vector<OccluderQuad>& out, float grid_scale_mm)
{
    const float scale_mm = SafeGridScaleMm(grid_scale_mm);
    for(DisplayPlane3D* plane : DisplayPlaneManager::instance()->GetDisplayPlanes())
    {
        if(!plane || !plane->IsVisible())
        {
            continue;
        }

        const float width_units = MMToGridUnits(plane->GetWidthMM(), scale_mm);
        const float height_units = MMToGridUnits(plane->GetHeightMM(), scale_mm);
        if(width_units <= 0.0f || height_units <= 0.0f)
        {
            continue;
        }

        const float half_w = width_units * 0.5f;
        const float half_h = height_units * 0.5f;
        const Vector3D local_corners[4] = {
            {-half_w, -half_h, 0.0f},
            {half_w, -half_h, 0.0f},
            {half_w, half_h, 0.0f},
            {-half_w, half_h, 0.0f},
        };

        out.push_back(PlacedQuad(local_corners, plane->GetTransform(), Geometry3D::TransformDisplayPlaneLocalToWorld));
    }
}

void AppendScenePropOccluders(std::vector<OccluderQuad>& out, float grid_scale_mm)
{
    const float scale_mm = SafeGridScaleMm(grid_scale_mm);

    for(SceneProp3D* prop : ScenePropManager::instance()->GetSceneProps())
    {
        if(!prop || !prop->IsVisible())
        {
            continue;
        }

        const float w = MMToGridUnits(prop->GetWidthMM(), scale_mm);
        const float h = MMToGridUnits(prop->GetHeightMM(), scale_mm);
        const float d = MMToGridUnits(prop->GetDepthMM(), scale_mm);
        if(w <= 0.0f || h <= 0.0f || d <= 0.0f)
        {
            continue;
        }

        const float hw = w * 0.5f;
        const float hh = h * 0.5f;
        const float hd = d * 0.5f;
        const Transform3D& transform = prop->GetTransform();

        const bool is_mesh = prop->GetShape() == ScenePropShape::Mesh;
        if(is_mesh)
        {
            const filesystem::path abs = ScenePropMeshPaths::Resolve(prop->GetMeshAsset());
            const MeshImport::TriangleMesh* mesh = ScenePropMeshCache::instance()->GetOrLoad(abs.u8string());
            if(prop->GetMeshBodyKind() == ScenePropFaceKind::Glass || !mesh || mesh->empty())
            {
                continue;
            }
        }
        for(int face_i = 0; face_i < SceneProp3D::kFaceCount; ++face_i)
        {
            const ScenePropFace face = (ScenePropFace)face_i;
            if(!is_mesh && prop->GetFaceKind(face) == ScenePropFaceKind::Glass)
            {
                continue;
            }
            Vector3D local[4];
            SceneProp3D::FaceLocalCorners(face, hw, hh, hd, local);
            out.push_back(PlacedQuad(local, transform, Geometry3D::TransformLocalToWorldScaled));
        }
    }
}

} // namespace SpatialLighting
