// SPDX-License-Identifier: GPL-2.0-or-later

#include "LEDViewport3D.h"
#include "ControllerLayout3D.h"
#include "VirtualReferencePoint3D.h"
#include "viewport/MeshGeometry.h"
#include "viewport/ViewportMath.h"

#include <algorithm>
#include <cmath>
#include <vector>

using MeshGeometry::PushPosColor;
using MeshGeometry::AppendAxisAlignedBoxEdges;
using MeshGeometry::AppendFlatQuadXY;
using MeshGeometry::AppendFlatQuadBorderXY;
using MeshGeometry::AppendCircleLineLoopXY;
using MeshGeometry::AppendCircleLineLoopXZ;
using MeshGeometry::AppendUVSphere;
using Shape = ViewportRenderer::Shape;
using Style = ViewportRenderer::Style;

static constexpr float kPi = 3.14159265f;

float LEDViewport3D::ReferencePointRadius(const VirtualReferencePoint3D* point) const
{
    const float real_mm = (point->GetType() == REF_POINT_USER) ? 100.0f : 25.0f;
    return std::max(MMToGridUnits(real_mm, grid_scale_mm), ViewHeightAt(point->GetPosition()) * 0.008f);
}

void LEDViewport3D::DrawLightBlockerLayers()
{
    if(!controller_transforms)
    {
        return;
    }
    constexpr float kCellFillR = 0.22f;
    constexpr float kCellFillG = 0.14f;
    constexpr float kCellFillB = 0.29f;
    constexpr float kCellFillA = 0.38f;
    constexpr float kBorderR = 0.47f;
    constexpr float kBorderG = 0.27f;
    constexpr float kBorderB = 0.63f;
    constexpr float kBorderA = 0.85f;

    for(size_t i = 0; i < controller_transforms->size(); i++)
    {
        ControllerTransform* ctrl = (*controller_transforms)[i].get();
        if(!ctrl || ctrl->hidden_by_virtual || !ctrl->virtual_controller)
        {
            continue;
        }

        VirtualController3D* layout = ctrl->virtual_controller;
        const std::vector<CustomControllerLightBlocker>& blockers = layout->GetLightBlockers();
        if(blockers.empty())
        {
            continue;
        }

        const Vector3D led_center = ControllerLayout3D::GetLedLocalCenter(ctrl);

        const bool is_primary = ((int)i == selected_controller_idx);
        const bool is_selected = IsControllerSelected((int)i);
        const float cell_alpha = is_primary ? 0.50f : (is_selected ? 0.44f : kCellFillA);
        const float border_width = is_primary ? 2.5f : (is_selected ? 2.0f : 1.0f);

        const ViewportMat4 model = ViewportMath::Multiply(
            ViewportMath::FromTransform3D(ctrl->transform),
            ViewportMath::Translation(-led_center.x, -led_center.y, -led_center.z));

        std::vector<float> fills;
        std::vector<float> borders;
        fills.reserve(blockers.size() * 6 * 6);
        borders.reserve(blockers.size() * 8 * 6);

        for(const CustomControllerLightBlocker& blocker : blockers)
        {
            Vector3D local_min{};
            Vector3D local_max{};
            layout->CellLocalBoundsMm(blocker.x, blocker.y, blocker.z, &local_min, &local_max);
            const float x0 = MMToGridUnits(local_min.x, grid_scale_mm);
            const float y0 = MMToGridUnits(local_min.y, grid_scale_mm);
            const float x1 = MMToGridUnits(local_max.x, grid_scale_mm);
            const float y1 = MMToGridUnits(local_max.y, grid_scale_mm);
            const float z_plane = MMToGridUnits(local_max.z, grid_scale_mm);

            AppendFlatQuadXY(fills, x0, y0, x1, y1, z_plane, kCellFillR, kCellFillG, kCellFillB);
            AppendFlatQuadBorderXY(borders, x0, y0, x1, y1, z_plane, kBorderR, kBorderG, kBorderB);
        }

        renderer_.Draw(Shape::Triangles, fills, {Style::SeeThrough, cell_alpha, 1.0f, &model});
        renderer_.Draw(Shape::Lines, borders, {Style::SeeThrough, kBorderA, border_width, &model});
    }
}

void LEDViewport3D::DrawUserFigure()
{
    if(!reference_points)
    {
        return;
    }

    for(size_t idx = 0; idx < reference_points->size(); idx++)
    {
        VirtualReferencePoint3D* ref_point = (*reference_points)[idx].get();
        if(ref_point->GetType() != REF_POINT_USER || !ref_point->IsVisible())
        {
            continue;
        }

        const bool is_selected = ((int)idx == selected_ref_point_idx);
        const RGBColor color = ref_point->GetDisplayColor();

        const float r = RGBGetRValue(color) / 255.0f;
        const float g = RGBGetGValue(color) / 255.0f;
        const float b = RGBGetBValue(color) / 255.0f;
        /* Drawn 0.4 across, then sized. */
        const float head_radius = 0.4f;
        Transform3D placed = ref_point->GetTransform();
        const float size = ReferencePointRadius(ref_point) / head_radius;
        placed.scale = {size, size, size};
        const ViewportMat4 model = ViewportMath::FromTransform3D(placed);
        const int segments = 20;

        std::vector<float> lines;
        AppendCircleLineLoopXY(lines, head_radius, segments, r, g, b);
        for(int i = 0; i < 10; ++i)
        {
            const float t0 = (float)i / 10.0f;
            const float t1 = (float)(i + 1) / 10.0f;
            const float a0 = kPi + t0 * kPi;
            const float a1 = kPi + t1 * kPi;
            PushPosColor(lines, 0.25f * std::cos(a0), -0.05f + 0.25f * std::sin(a0), 0.0f, r, g, b);
            PushPosColor(lines, 0.25f * std::cos(a1), -0.05f + 0.25f * std::sin(a1), 0.0f, r, g, b);
        }
        renderer_.Draw(Shape::Lines, lines, {Style::Solid, 1.0f, 1.0f, &model});

        const std::vector<float> eyes = {
            -0.15f, 0.1f, 0.0f, r, g, b,
            0.15f, 0.1f, 0.0f, r, g, b,
        };
        renderer_.Draw(Shape::Dots, eyes, {Style::Solid, 1.0f, 6.0f, &model});

        if(is_selected)
        {
            const float box_size = head_radius * 1.5f;
            std::vector<float> sel;
            AppendAxisAlignedBoxEdges(sel, -box_size, -box_size, -box_size, box_size, box_size, box_size, 1.0f, 1.0f, 0.0f);
            renderer_.Draw(Shape::Lines, sel, {Style::OnTop, 1.0f, 3.0f, &model});
        }

        break;
    }
}

void LEDViewport3D::DrawReferencePoints()
{
    if(!reference_points)
    {
        return;
    }

    const int segments = 16;
    const int rings = 12;

    for(size_t idx = 0; idx < reference_points->size(); idx++)
    {
        VirtualReferencePoint3D* ref_point = (*reference_points)[idx].get();
        if(!ref_point->IsVisible() || ref_point->GetType() == REF_POINT_USER)
        {
            continue;
        }

        const bool is_selected = ((int)idx == selected_ref_point_idx);
        const RGBColor color = ref_point->GetDisplayColor();

        const float r = RGBGetRValue(color) / 255.0f;
        const float g = RGBGetGValue(color) / 255.0f;
        const float b = RGBGetBValue(color) / 255.0f;
        Transform3D placed = ref_point->GetTransform();
        placed.scale = {1.0f, 1.0f, 1.0f};
        const ViewportMat4 model = ViewportMath::FromTransform3D(placed);
        const float sphere_radius = ReferencePointRadius(ref_point);

        std::vector<float> sphere;
        AppendUVSphere(sphere, sphere_radius, segments, rings, r, g, b);
        renderer_.Draw(Shape::Triangles, sphere, {Style::Solid, 1.0f, 1.0f, &model});

        std::vector<float> ring;
        if(is_selected)
        {
            AppendCircleLineLoopXZ(ring, sphere_radius, segments, 1.0f, 1.0f, 0.0f);
        }
        else
        {
            AppendCircleLineLoopXZ(ring, sphere_radius, segments, r * 0.5f, g * 0.5f, b * 0.5f);
        }
        renderer_.Draw(Shape::Lines, ring, {Style::Solid, 1.0f, is_selected ? 4.0f : 1.0f, &model});

        if(is_selected)
        {
            const float box_size = sphere_radius * 1.5f;
            std::vector<float> sel;
            AppendAxisAlignedBoxEdges(sel, -box_size, -box_size, -box_size, box_size, box_size, box_size, 1.0f, 1.0f, 0.0f);
            renderer_.Draw(Shape::Lines, sel, {Style::OnTop, 1.0f, 3.0f, &model});
        }
    }
}
