// SPDX-License-Identifier: GPL-2.0-or-later

#include "Gizmo3D.h"
#include "viewport/MeshGeometry.h"

#include <algorithm>
#include <cmath>

using namespace ViewportRay;

static constexpr float kTwoPi = 6.28318531f;

/* Match the wall labels: X red, Y blue (floor and ceiling), Z green (front and back). */
static constexpr Vector3D kAxisColors[3] = {{0.95f, 0.18f, 0.15f}, {0.20f, 0.45f, 0.95f}, {0.20f, 0.85f, 0.25f}};
static constexpr Vector3D kCentreColor = {1.00f, 0.85f, 0.20f};
static constexpr Vector3D kFreeMoveColor = {0.55f, 0.35f, 0.95f};

/* `along` an axis and `u`, `v` across it. Going from u to v turns the way the axis does. */
static Vector3D OnAxis(int axis, float along, float u, float v)
{
    return (axis == 0) ? Vector3D{along, u, v} : (axis == 1) ? Vector3D{v, along, u} : Vector3D{u, v, along};
}

static void AddTriangle(std::vector<float>& out, const Vector3D& a, const Vector3D& b, const Vector3D& c,
                        const Vector3D& color)
{
    MeshGeometry::PushTri(out, a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z, color.x, color.y, color.z);
}

static void AddQuad(std::vector<float>& out, const Vector3D& a, const Vector3D& b, const Vector3D& c, const Vector3D& d,
                    const Vector3D& color)
{
    AddTriangle(out, a, b, c, color);
    AddTriangle(out, a, c, d, color);
}

static void AddCube(std::vector<float>& out, const Vector3D& at, float half, const Vector3D& color)
{
    MeshGeometry::AppendAxisAlignedBoxFaces(out, at.x - half, at.y - half, at.z - half, at.x + half, at.y + half,
                                            at.z + half, color.x, color.y, color.z);
}

static void AddCylinder(std::vector<float>& out, int axis, float from, float to, float radius, const Vector3D& color)
{
    const int sides = 10;
    for(int i = 0; i < sides; ++i)
    {
        const float a = kTwoPi * (float)i / (float)sides;
        const float b = kTwoPi * (float)(i + 1) / (float)sides;
        const float au = std::cos(a) * radius;
        const float av = std::sin(a) * radius;
        const float bu = std::cos(b) * radius;
        const float bv = std::sin(b) * radius;
        AddQuad(out, OnAxis(axis, from, au, av), OnAxis(axis, from, bu, bv), OnAxis(axis, to, bu, bv),
                OnAxis(axis, to, au, av), color);
    }
}

static void AddCone(std::vector<float>& out, int axis, float tip, float length, float radius, const Vector3D& color)
{
    const int sides = 12;
    const float base = tip - length;
    for(int i = 0; i < sides; ++i)
    {
        const float a = kTwoPi * (float)i / (float)sides;
        const float b = kTwoPi * (float)(i + 1) / (float)sides;
        const Vector3D p = OnAxis(axis, base, std::cos(a) * radius, std::sin(a) * radius);
        const Vector3D q = OnAxis(axis, base, std::cos(b) * radius, std::sin(b) * radius);
        AddTriangle(out, OnAxis(axis, tip, 0.0f, 0.0f), p, q, color);
        AddTriangle(out, OnAxis(axis, base, 0.0f, 0.0f), q, p, color);
    }
}

static Vector3D OnRing(int axis, float radius, float tube, float round, float around)
{
    const float out = radius + tube * std::cos(around);
    return OnAxis(axis, tube * std::sin(around), out * std::cos(round), out * std::sin(round));
}

static void AddRing(std::vector<float>& out, int axis, float radius, float tube, const Vector3D& color)
{
    const int steps = 48;
    const int sides = 6;
    for(int i = 0; i < steps; ++i)
    {
        const float a = kTwoPi * (float)i / (float)steps;
        const float b = kTwoPi * (float)(i + 1) / (float)steps;
        for(int j = 0; j < sides; ++j)
        {
            const float c = kTwoPi * (float)j / (float)sides;
            const float d = kTwoPi * (float)(j + 1) / (float)sides;
            AddQuad(out, OnRing(axis, radius, tube, a, c), OnRing(axis, radius, tube, a, d),
                    OnRing(axis, radius, tube, b, d), OnRing(axis, radius, tube, b, c), color);
        }
    }
}

Vector3D Gizmo3D::HandleColor(GizmoAxis axis) const
{
    const GizmoAxis lit = dragging_ ? selected_axis_ : hover_axis_;
    if(lit == axis)
    {
        return {1.0f, 1.0f, 1.0f};
    }
    const Vector3D& color = (axis != GIZMO_AXIS_CENTER)       ? kAxisColors[axis]
                            : (mode_ == GIZMO_MODE_FREEROAM) ? kFreeMoveColor
                                                             : kCentreColor;
    return Times(color, lit == GIZMO_AXIS_NONE ? 1.0f : 0.55f);
}

void Gizmo3D::BuildDrawMesh(GizmoDrawMesh& mesh) const
{
    if(!target_)
    {
        return;
    }
    switch(mode_)
    {
        case GIZMO_MODE_MOVE:
            AppendArrows(mesh);
            break;
        case GIZMO_MODE_ROTATE:
            AppendRings(mesh);
            break;
        case GIZMO_MODE_SCALE:
            AppendSizeArms(mesh);
            break;
        case GIZMO_MODE_SKEW:
            AppendSkewArms(mesh);
            break;
        case GIZMO_MODE_FREEROAM:
            AppendFreeMove(mesh);
            return;
    }
    AddCube(mesh.triangles, {0.0f, 0.0f, 0.0f}, centre_half_, HandleColor(GIZMO_AXIS_CENTER));
}

void Gizmo3D::AppendArrows(GizmoDrawMesh& mesh) const
{
    const float head = std::max(size_ * 0.22f, tip_radius_ * 2.0f);
    for(int axis = 0; axis < 3; ++axis)
    {
        const Vector3D color = HandleColor((GizmoAxis)axis);
        AddCylinder(mesh.triangles, axis, size_ * 0.12f, size_ - head, shaft_radius_, color);
        AddCone(mesh.triangles, axis, size_, head, tip_radius_, color);
    }
}

void Gizmo3D::AppendRings(GizmoDrawMesh& mesh) const
{
    for(int axis = 0; axis < 3; ++axis)
    {
        AddRing(mesh.triangles, axis, size_, shaft_radius_, HandleColor((GizmoAxis)axis));
    }

    const float turned = turned_degrees_ * kTwoPi / 360.0f;
    if(!dragging_ || std::fabs(turned) < 1e-4f)
    {
        return;
    }
    /* How far it has been turned, as an arc from where it was grabbed. */
    const float radius = size_ * 1.06f;
    const int steps = std::clamp((int)std::lround(std::fabs(turned) * 48.0f / kTwoPi), 6, 48);
    for(int i = 0; i < steps; ++i)
    {
        for(int end = i; end <= i + 1; ++end)
        {
            const float angle = ring_start_angle_ + turned * (float)end / (float)steps;
            const Vector3D p = OnAxis(selected_axis_, 0.0f, std::cos(angle) * radius, std::sin(angle) * radius);
            MeshGeometry::PushPosColor(mesh.lines, p.x, p.y, p.z, 1.0f, 1.0f, 1.0f);
        }
    }
}

void Gizmo3D::AppendSizeArms(GizmoDrawMesh& mesh) const
{
    for(int axis = 0; axis < 3; ++axis)
    {
        const Vector3D color = HandleColor((GizmoAxis)axis);
        AddCylinder(mesh.triangles, axis, size_ * 0.12f, size_, shaft_radius_, color);
        AddCube(mesh.triangles, OnAxis(axis, size_, 0.0f, 0.0f), tip_radius_ * 0.8f, color);
    }
}

void Gizmo3D::AppendSkewArms(GizmoDrawMesh& mesh) const
{
    const float head = std::max(size_ * 0.14f, tip_radius_ * 2.0f);
    for(int axis = 0; axis < 3; ++axis)
    {
        const Vector3D color = HandleColor((GizmoAxis)axis);
        AddCylinder(mesh.triangles, axis, size_ * 0.12f, size_ - head * 0.5f, shaft_radius_, color);
        /* A flat, leaning head tells it from Move. */
        AddTriangle(mesh.triangles, OnAxis(axis, size_, 0.0f, 0.0f),
                    OnAxis(axis, size_ - head, tip_radius_, tip_radius_ * 0.5f),
                    OnAxis(axis, size_ - head, -tip_radius_, -tip_radius_ * 0.5f), color);
    }
}

void Gizmo3D::AppendFreeMove(GizmoDrawMesh& mesh) const
{
    const Vector3D color = HandleColor(GIZMO_AXIS_CENTER);
    AddCylinder(mesh.triangles, 1, 0.0f, size_, shaft_radius_, color);
    AddCube(mesh.triangles, {0.0f, size_, 0.0f}, tip_radius_, color);
    AddCube(mesh.triangles, {0.0f, 0.0f, 0.0f}, centre_half_, color);
}
