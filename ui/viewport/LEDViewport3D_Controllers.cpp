// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstring>
#include "DeviceLedSender.h"
#include "LEDViewport3D.h"
#include "ControllerLayout3D.h"
#include "Colors.h"
#include "viewport/MeshGeometry.h"
#include "viewport/ViewportMath.h"

#include <vector>

using MeshGeometry::PushPosColor;
using MeshGeometry::AppendAxisAlignedBoxFaces;
using MeshGeometry::AppendAxisAlignedBoxEdges;
using MeshGeometry::AppendControllerIndicatorSphere;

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
        cache.box = ControllerBounds(ctrl);
        cache.strip_samples.clear();
        ControllerLayout3D::BuildViewportStripDrawSamples(ctrl, cache.strip_samples);
        std::vector<float> indicator;
        AppendControllerIndicatorSphere(indicator,
                                        (cache.box.lo.x + cache.box.hi.x) * 0.5f,
                                        cache.box.hi.y,
                                        (cache.box.lo.z + cache.box.hi.z) * 0.5f,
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
                                  cache.box.lo.x, cache.box.lo.y, cache.box.lo.z,
                                  cache.box.hi.x, cache.box.hi.y, cache.box.hi.z,
                                  face_r, face_g, face_b);
        renderer_.Upload(cache.faces, ViewportRenderer::Shape::Triangles, faces);
        std::vector<float> edges;
        AppendAxisAlignedBoxEdges(edges,
                                  cache.box.lo.x, cache.box.lo.y, cache.box.lo.z,
                                  cache.box.hi.x, cache.box.hi.y, cache.box.hi.z,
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
        if(ctrl->hidden_by_virtual || ctrl->IsWaiting())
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
        look.size = ledPreviewPointSize();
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
           && DeviceLedSender::GlobalLedIndex(led_pos.controller, led_pos.zone_idx, led_pos.led_idx, &global_led_idx))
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

Bounds3D LEDViewport3D::ControllerBounds(const ControllerTransform* ctrl) const
{
    Bounds3D box;
    for(const LEDPosition3D& led : ctrl->led_positions)
    {
        box.Add(led.local_position);
    }
    if(ctrl->virtual_controller)
    {
        for(const CustomControllerLightBlocker& blocker : ctrl->virtual_controller->GetLightBlockers())
        {
            Vector3D lo{};
            Vector3D hi{};
            ctrl->virtual_controller->CellLocalBoundsMm(blocker.x, blocker.y, blocker.z, &lo, &hi);
            box.Add({MMToGridUnits(lo.x, grid_scale_mm), MMToGridUnits(lo.y, grid_scale_mm),
                     MMToGridUnits(lo.z, grid_scale_mm)});
            box.Add({MMToGridUnits(hi.x, grid_scale_mm), MMToGridUnits(hi.y, grid_scale_mm),
                     MMToGridUnits(hi.z, grid_scale_mm)});
        }
    }
    box.WidenFlatSides(0.2f);

    const float room = 0.1f;
    box.lo = {box.lo.x - room, box.lo.y - room, box.lo.z - room};
    box.hi = {box.hi.x + room, box.hi.y + room, box.hi.z + room};
    return box;
}
