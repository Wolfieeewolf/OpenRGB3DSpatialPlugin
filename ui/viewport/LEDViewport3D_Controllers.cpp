// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstring>
#include "DeviceLedSender.h"
#include "LEDViewport3D.h"
#include "ControllerDisplayUtils.h"
#include "ControllerLayout3D.h"
#include "Colors.h"
#include "viewport/MeshGeometry.h"
#include "viewport/ViewportMath.h"

#include <cmath>
#include <vector>

using MeshGeometry::PushPosColor;
using MeshGeometry::AppendAxisAlignedBoxFaces;
using MeshGeometry::AppendAxisAlignedBoxEdges;
using MeshGeometry::AppendControllerIndicatorSphere;

static void ExpandBoundsForBlockerCell(Vector3D& min_bounds,
                                Vector3D& max_bounds,
                                float x0,
                                float y0,
                                float z0,
                                float x1,
                                float y1,
                                float z1)
{
    if(x0 < min_bounds.x)
    {
        min_bounds.x = x0;
    }
    if(y0 < min_bounds.y)
    {
        min_bounds.y = y0;
    }
    if(z0 < min_bounds.z)
    {
        min_bounds.z = z0;
    }
    if(x1 > max_bounds.x)
    {
        max_bounds.x = x1;
    }
    if(y1 > max_bounds.y)
    {
        max_bounds.y = y1;
    }
    if(z1 > max_bounds.z)
    {
        max_bounds.z = z1;
    }
}

static bool TryGetViewportGlobalLedIndex(RGBControllerInterface* controller,
                                  unsigned int zone_idx,
                                  unsigned int led_idx,
                                  unsigned int* global_led_idx)
{
    return DeviceLedSender::GlobalLedIndex(controller, zone_idx, led_idx, global_led_idx);
}

LEDViewport3D::ControllerDrawCache& LEDViewport3D::controllerDrawCache(ControllerTransform* ctrl, int selection_state)
{
    ControllerDrawCache& cache = controller_draw_cache_[ctrl];

    /* What the box and LED samples are built from: any layout recompute anywhere, the grid
       scale, and this device's own LED count / first and last LED / blocker count (catches an
       edit that skipped the layout revision). */
    std::uint64_t key = 1469598103934665603ull;
    auto mix = [&key](std::uint64_t v) { key = (key ^ v) * 1099511628211ull; };
    auto mix_f = [&mix](float f) { std::uint32_t u = 0; std::memcpy(&u, &f, sizeof(u)); mix(u); };
    mix(ControllerLayout3D::LayoutRevision());
    mix_f(grid_scale_mm);
    mix(ctrl->led_positions.size());
    if(!ctrl->led_positions.empty())
    {
        const Vector3D& p0 = ctrl->led_positions.front().local_position;
        const Vector3D& p1 = ctrl->led_positions.back().local_position;
        mix_f(p0.x); mix_f(p0.y); mix_f(p0.z);
        mix_f(p1.x); mix_f(p1.y); mix_f(p1.z);
    }
    mix(ctrl->virtual_controller ? ctrl->virtual_controller->GetLightBlockers().size() : 0u);

    const bool geometry_changed = !cache.faces.IsValid() || cache.key != key;
    if(geometry_changed)
    {
        cache.key = key;
        CalculateControllerBounds(ctrl, cache.min_bounds, cache.max_bounds);
        cache.strip_samples.clear();
        ControllerLayout3D::BuildViewportStripDrawSamples(ctrl, grid_scale_mm, cache.strip_samples);
        std::vector<float> indicator;
        AppendControllerIndicatorSphere(indicator,
                                        (cache.min_bounds.x + cache.max_bounds.x) * 0.5f,
                                        cache.max_bounds.y,
                                        (cache.min_bounds.z + cache.max_bounds.z) * 0.5f,
                                        0.15f,
                                        8);
        renderer_.Upload(cache.indicator, ViewportRenderer::Shape::Triangles, indicator);
    }

    if(geometry_changed || cache.selection_state != selection_state)
    {
        cache.selection_state = selection_state;
        float face_r = 0.42f, face_g = 0.46f, face_b = 0.52f;
        float edge_r = 0.50f, edge_g = 0.54f, edge_b = 0.60f;
        cache.face_alpha = 0.10f;
        cache.edge_width = 1.0f;
        if(selection_state == 2)
        {
            face_r = 0.95f; face_g = 0.85f; face_b = 0.20f;
            edge_r = 1.0f;  edge_g = 0.95f; edge_b = 0.35f;
            cache.face_alpha = 0.18f;
            cache.edge_width = 2.0f;
        }
        else if(selection_state == 1)
        {
            face_r = 0.90f; face_g = 0.70f; face_b = 0.15f;
            edge_r = 1.0f;  edge_g = 0.80f; edge_b = 0.25f;
            cache.face_alpha = 0.14f;
            cache.edge_width = 1.75f;
        }
        std::vector<float> faces;
        AppendAxisAlignedBoxFaces(faces,
                                  cache.min_bounds.x, cache.min_bounds.y, cache.min_bounds.z,
                                  cache.max_bounds.x, cache.max_bounds.y, cache.max_bounds.z,
                                  face_r, face_g, face_b);
        renderer_.Upload(cache.faces, ViewportRenderer::Shape::Triangles, faces);
        std::vector<float> edges;
        AppendAxisAlignedBoxEdges(edges,
                                  cache.min_bounds.x, cache.min_bounds.y, cache.min_bounds.z,
                                  cache.max_bounds.x, cache.max_bounds.y, cache.max_bounds.z,
                                  edge_r, edge_g, edge_b);
        renderer_.Upload(cache.edges, ViewportRenderer::Shape::Lines, edges);
    }
    return cache;
}

void LEDViewport3D::DrawControllers()
{
    if(!controller_transforms)
    {
        return;
    }
    /* Free the caches of devices that are gone. */
    for(std::map<const ControllerTransform *, ControllerDrawCache>::iterator it = controller_draw_cache_.begin(); it != controller_draw_cache_.end();)
    {
        bool alive = false;
        for(const std::unique_ptr<ControllerTransform>& t : *controller_transforms)
        {
            if(t.get() == it->first && !t->hidden_by_virtual)
            {
                alive = true;
                break;
            }
        }
        if(alive)
        {
            ++it;
            continue;
        }
        it = controller_draw_cache_.erase(it);
    }

    for(size_t i = 0; i < controller_transforms->size(); i++)
    {
        ControllerTransform* ctrl = (*controller_transforms)[i].get();
        if(!ctrl || ctrl->hidden_by_virtual)
        {
            continue;
        }

        const int selection_state = ((int)i == selected_controller_idx) ? 2 : (IsControllerSelected((int)i) ? 1 : 0);
        ControllerDrawCache& cache = controllerDrawCache(ctrl, selection_state);

        /* Same LED-only pivot as UpdateWorldPositions — blockers must not shift draw vs effects. */
        const Vector3D led_center = ControllerLayout3D::GetLedLocalCenter(ctrl);

        // Match effect world space: T×R×S×(-led_center).
        const ViewportMat4 model = ViewportMath::Multiply(
            ViewportMath::FromTransform3D(ctrl->transform),
            ViewportMath::Translation(-led_center.x, -led_center.y, -led_center.z));

        ViewportRenderer::Look look;
        look.model = &model;

        /* The box must not hide its own LEDs. */
        look.style = ViewportRenderer::Style::SeeThrough;
        look.alpha = cache.face_alpha;
        renderer_.Draw(cache.faces, look);

        look.style = ViewportRenderer::Style::Solid;
        look.alpha = 1.0f;
        look.size = ledPreviewPointSizeGl();
        collectLedVertices(ctrl, cache);
        renderer_.Draw(ViewportRenderer::Shape::Dots, led_vertices_, look);

        look.size = cache.edge_width;
        renderer_.Draw(cache.edges, look);
        renderer_.Draw(cache.indicator, look);
    }
}

/* Positions are cached; only this frame's colours are looked up. */
void LEDViewport3D::collectLedVertices(ControllerTransform* ctrl, const ControllerDrawCache& cache)
{
    led_vertices_.clear();
    if(!ctrl->controller && !ctrl->virtual_controller)
    {
        return;
    }
    const size_t led_count = ctrl->led_positions.size();

    auto resolve_mapped_led_color = [](const LEDPosition3D& led_pos) -> RGBColor
    {
        /* The frame we built already says what this LED shows: no need to ask the device
           (that read waits whenever the device is busy writing). */
        if(led_pos.preview_color != LED_PREVIEW_UNSET)
        {
            return led_pos.preview_color;
        }

        /* No frame yet: the device's own colour, or white when there is none to read. */
        unsigned int global_led_idx = 0;
        if(led_pos.controller
           && TryGetViewportGlobalLedIndex(led_pos.controller, led_pos.zone_idx, led_pos.led_idx, &global_led_idx))
        {
            return led_pos.controller->GetColor(global_led_idx);
        }
        return (RGBColor)0x00FFFFFF;
    };

    led_vertices_.reserve(cache.strip_samples.size() * 6);
    for(const ControllerLayout3D::ViewportStripDrawSample& sample : cache.strip_samples)
    {
        if(sample.logical_index >= led_count)
        {
            continue;
        }
        const RGBColor mapped_color = resolve_mapped_led_color(ctrl->led_positions[sample.logical_index]);
        const float    r            = static_cast<float>(RGBGetRValue(mapped_color)) / 255.0f;
        const float    g            = static_cast<float>(RGBGetGValue(mapped_color)) / 255.0f;
        const float    b            = static_cast<float>(RGBGetBValue(mapped_color)) / 255.0f;

        PushPosColor(led_vertices_, sample.position.x, sample.position.y, sample.position.z, r, g, b);
    }
}

void LEDViewport3D::CalculateControllerBounds(const ControllerTransform* ctrl, Vector3D& min_bounds, Vector3D& max_bounds) const
{
    bool have_bounds = false;
    if(ctrl && !ctrl->led_positions.empty())
    {
        Vector3D first_pos = ctrl->led_positions[0].local_position;
        min_bounds = first_pos;
        max_bounds = first_pos;
        have_bounds = true;

        for(unsigned int i = 0; i < ctrl->led_positions.size(); i++)
        {
            const Vector3D& pos = ctrl->led_positions[i].local_position;

            if(pos.x < min_bounds.x)
            {
                min_bounds.x = pos.x;
            }
            if(pos.y < min_bounds.y)
            {
                min_bounds.y = pos.y;
            }
            if(pos.z < min_bounds.z)
            {
                min_bounds.z = pos.z;
            }

            if(pos.x > max_bounds.x)
            {
                max_bounds.x = pos.x;
            }
            if(pos.y > max_bounds.y)
            {
                max_bounds.y = pos.y;
            }
            if(pos.z > max_bounds.z)
            {
                max_bounds.z = pos.z;
            }
        }
    }

    if(ctrl && ctrl->virtual_controller)
    {
        for(const CustomControllerLightBlocker& blocker : ctrl->virtual_controller->GetLightBlockers())
        {
            Vector3D local_min{};
            Vector3D local_max{};
            ctrl->virtual_controller->CellLocalBoundsMm(blocker.x, blocker.y, blocker.z, &local_min, &local_max);
            const float x0 = MMToGridUnits(local_min.x, grid_scale_mm);
            const float y0 = MMToGridUnits(local_min.y, grid_scale_mm);
            const float z0 = MMToGridUnits(local_min.z, grid_scale_mm);
            const float x1 = MMToGridUnits(local_max.x, grid_scale_mm);
            const float y1 = MMToGridUnits(local_max.y, grid_scale_mm);
            const float z1 = MMToGridUnits(local_max.z, grid_scale_mm);

            if(!have_bounds)
            {
                min_bounds = {x0, y0, z0};
                max_bounds = {x1, y1, z1};
                have_bounds = true;
            }
            else
            {
                ExpandBoundsForBlockerCell(min_bounds, max_bounds, x0, y0, z0, x1, y1, z1);
            }
        }
    }

    if(!have_bounds)
    {
        min_bounds = {-0.5f, -0.5f, -0.5f};
        max_bounds = {0.5f, 0.5f, 0.5f};
        return;
    }

    float size_x = max_bounds.x - min_bounds.x;
    float size_y = max_bounds.y - min_bounds.y;
    float size_z = max_bounds.z - min_bounds.z;

    float min_dimension = 0.2f;

    if(size_x < 0.001f)
    {
        float center_x = (min_bounds.x + max_bounds.x) * 0.5f;
        min_bounds.x = center_x - min_dimension;
        max_bounds.x = center_x + min_dimension;
    }
    if(size_y < 0.001f)
    {
        float center_y = (min_bounds.y + max_bounds.y) * 0.5f;
        min_bounds.y = center_y - min_dimension;
        max_bounds.y = center_y + min_dimension;
    }
    if(size_z < 0.001f)
    {
        float center_z = (min_bounds.z + max_bounds.z) * 0.5f;
        min_bounds.z = center_z - min_dimension;
        max_bounds.z = center_z + min_dimension;
    }

    float padding = 0.1f;
    min_bounds.x -= padding;
    min_bounds.y -= padding;
    min_bounds.z -= padding;
    max_bounds.x += padding;
    max_bounds.y += padding;
    max_bounds.z += padding;
}

Vector3D LEDViewport3D::GetControllerCenter(const ControllerTransform* ctrl) const
{
    return ControllerLayout3D::GetControllerCenterWorld(ctrl);
}

Vector3D LEDViewport3D::GetControllerSize(const ControllerTransform* ctrl) const
{
    Vector3D min_bounds, max_bounds;
    CalculateControllerBounds(ctrl, min_bounds, max_bounds);

    return {
        max_bounds.x - min_bounds.x,
        max_bounds.y - min_bounds.y,
        max_bounds.z - min_bounds.z
    };
}
