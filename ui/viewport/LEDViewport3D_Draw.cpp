// SPDX-License-Identifier: GPL-2.0-or-later

#include <QFontMetrics>

#include <cmath>
#include <algorithm>

#include "LEDViewport3D.h"
#include "gpu/GpuSupport.h"
#include "viewport/MeshGeometry.h"
#include "viewport/ViewportLabels.h"
#include "viewport/ViewportMath.h"

#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

using MeshGeometry::PushPosColor;
using Shape = ViewportRenderer::Shape;
using Style = ViewportRenderer::Style;

static const char* GizmoModeLabel(GizmoMode mode)
{
    switch(mode)
    {
        case GIZMO_MODE_ROTATE:   return "Rotate";
        case GIZMO_MODE_SCALE:    return "Scale";
        case GIZMO_MODE_SKEW:     return "Skew";
        case GIZMO_MODE_FREEROAM: return "Freeroam";
        default:                  return "Move";
    }
}

static void PushLine(std::vector<float>& out, float x0, float y0, float z0, float x1, float y1, float z1,
                     float r, float g, float b)
{
    PushPosColor(out, x0, y0, z0, r, g, b);
    PushPosColor(out, x1, y1, z1, r, g, b);
}

void LEDViewport3D::render(QRhiCommandBuffer* commands)
{
    /* Qt hands over no commands when it could not start a frame. */
    if(!commands || !GpuSupport::QtMatches())
    {
        return;
    }
    const ViewportFrame frame = BuildViewportFrame();
    syncPickMatricesFromFrame(frame);
    renderer_.BeginFrame(ViewportMath::Multiply(frame.projection, frame.scene), renderTarget()->pixelSize());
    if(viewport_paint_enabled_ && width() >= 2 && height() >= 2)
    {
        drawScene();
    }
    renderer_.EndFrame(commands, renderTarget());
}

void LEDViewport3D::drawScene()
{
    DrawRoomFloor();
    DrawRoomWalls();
    DrawGrid();
    DrawAxes();
    DrawRoomBoundary();
    if(room_viewport_selected_)
    {
        DrawRoomViewportSelection();
    }

    DrawDisplayPlanes();
    DrawSceneProps();
    if(show_room_grid_overlay)
    {
        DrawRoomGridOverlay();
    }
    DrawControllers();
    DrawLightBlockerLayers();
    DrawUserFigure();
    DrawReferencePoints();
    DrawEffectVolume();

    const bool has_controller_selected = (selected_controller_idx >= 0 && controller_transforms &&
                                          selected_controller_idx < (int)controller_transforms->size());
    const bool has_ref_point_selected = (selected_ref_point_idx >= 0 && reference_points &&
                                         selected_ref_point_idx < (int)reference_points->size());
    const bool has_display_plane_selected = (selected_display_plane_idx >= 0 && display_planes &&
                                             selected_display_plane_idx < (int)display_planes->size());
    const bool has_scene_prop_selected = (selected_scene_prop_idx_ >= 0 && scene_props_ &&
                                          selected_scene_prop_idx_ < (int)scene_props_->size());

    if(has_controller_selected || has_ref_point_selected || has_display_plane_selected
       || has_scene_prop_selected || effect_volume_active_)
    {
        syncGizmoScreenScale();
        drawGizmo();
    }
}

float LEDViewport3D::selectedObjectGizmoRadius() const
{
    /* Blend median + max so long thin runs aren't tiny, without matching full length. */
    auto characteristic = [](float a, float b, float c) {
        float med = a;
        float mx = a;
        if(b > mx)
        {
            mx = b;
        }
        if(c > mx)
        {
            mx = c;
        }
        float x = a, y = b, z = c;
        if(x > y)
        {
            std::swap(x, y);
        }
        if(y > z)
        {
            std::swap(y, z);
        }
        if(x > y)
        {
            std::swap(x, y);
        }
        med = y;
        return 0.65f * med + 0.35f * mx;
    };

    if(effect_volume_active_)
    {
        const Vector3D& p = effect_volume_.transform.position;
        const Vector3D& s = effect_volume_.transform.scale;
        float hx = std::fabs(s.x);
        float hy = std::fabs(s.y);
        float hz = std::fabs(s.z);
        /* Prefer the volume∩grid box so cover-from-origin domains don't inflate the gizmo. */
        if(effect_volume_grid_)
        {
            const GridContext3D& g = *effect_volume_grid_;
            const float x0 = std::max(p.x - hx, g.min_x);
            const float x1 = std::min(p.x + hx, g.max_x);
            const float y0 = std::max(p.y - hy, g.min_y);
            const float y1 = std::min(p.y + hy, g.max_y);
            const float z0 = std::max(p.z - hz, g.min_z);
            const float z1 = std::min(p.z + hz, g.max_z);
            hx = 0.5f * std::max(0.0f, x1 - x0);
            hy = 0.5f * std::max(0.0f, y1 - y0);
            hz = 0.5f * std::max(0.0f, z1 - z0);
        }
        return characteristic(hx, hy, hz);
    }

    if(selected_scene_prop_idx_ >= 0 && scene_props_ &&
       selected_scene_prop_idx_ < (int)scene_props_->size())
    {
        SceneProp3D* prop = (*scene_props_)[(size_t)selected_scene_prop_idx_].get();
        if(prop)
        {
            const Transform3D& t = prop->GetTransform();
            const float w = MMToGridUnits(prop->GetWidthMM(), grid_scale_mm) * std::max(t.scale.x, 0.001f);
            const float h = MMToGridUnits(prop->GetHeightMM(), grid_scale_mm) * std::max(t.scale.y, 0.001f);
            const float d = MMToGridUnits(prop->GetDepthMM(), grid_scale_mm) * std::max(t.scale.z, 0.001f);
            return characteristic(0.5f * w, 0.5f * h, 0.5f * d);
        }
    }

    if(selected_display_plane_idx >= 0 && display_planes &&
       selected_display_plane_idx < (int)display_planes->size())
    {
        DisplayPlane3D* plane = (*display_planes)[selected_display_plane_idx].get();
        if(plane)
        {
            const float w = MMToGridUnits(plane->GetWidthMM(), grid_scale_mm);
            const float h = MMToGridUnits(plane->GetHeightMM(), grid_scale_mm);
            return 0.5f * std::max(w, h);
        }
    }

    if(selected_controller_idx >= 0 && controller_transforms &&
       selected_controller_idx < (int)controller_transforms->size())
    {
        ControllerTransform* ctrl = (*controller_transforms)[selected_controller_idx].get();
        if(ctrl && !ctrl->hidden_by_virtual)
        {
            const Vector3D size = GetControllerSize(ctrl);
            const float sx = size.x * std::max(ctrl->transform.scale.x, 0.001f);
            const float sy = size.y * std::max(ctrl->transform.scale.y, 0.001f);
            const float sz = size.z * std::max(ctrl->transform.scale.z, 0.001f);
            return characteristic(0.5f * sx, 0.5f * sy, 0.5f * sz);
        }
    }

    /* Ref points and unknown targets stay screen-constant. */
    return 0.0f;
}

void LEDViewport3D::syncGizmoScreenScale()
{
    float gx = 0.0f;
    float gy = 0.0f;
    float gz = 0.0f;
    gizmo.GetPosition(gx, gy, gz);

    /* View-space |z| from the scene matrix used to draw the gizmo. */
    float depth = camera_distance;
    if(pick_matrices_valid_)
    {
        const float* mv = pick_scene_modelview_;
        const float vz = mv[2] * gx + mv[6] * gy + mv[10] * gz + mv[14];
        depth = std::fabs(vz);
    }

    if(!std::isfinite(depth) || depth < 0.01f)
    {
        depth = 0.01f;
    }
    if(depth > 5000.0f)
    {
        depth = 5000.0f;
    }
    float object_radius = selectedObjectGizmoRadius();
    if(!std::isfinite(object_radius) || object_radius < 0.0f)
    {
        object_radius = 0.0f;
    }
    gizmo.SetObjectRadius(object_radius);
    gizmo.SetScreenScale(depth, ViewportMath::kCameraFovyDegrees);
}

void LEDViewport3D::drawGizmo()
{
    if(!gizmo.IsActive())
    {
        return;
    }

    GizmoDrawMesh mesh;
    gizmo.buildDrawMesh(mesh);

    float gx = 0.0f;
    float gy = 0.0f;
    float gz = 0.0f;
    gizmo.GetPosition(gx, gy, gz);
    const ViewportMat4 model = ViewportMath::Translation(gx, gy, gz);

    renderer_.Draw(Shape::Triangles, mesh.triangle_interleaved, {Style::OnTop, 1.0f, 1.0f, &model});
    for(const GizmoDrawMesh::LineBatch& lines : mesh.line_batches)
    {
        renderer_.Draw(Shape::Lines, lines.interleaved, {Style::OnTop, 1.0f, lines.width, &model});
    }
}

void LEDViewport3D::refreshLabels()
{
    std::vector<ViewportLabels::Label> labels;
    const QFontMetrics metrics(ViewportLabels::LabelFont());
    const ViewportFrame frame = BuildViewportFrame();

    /* Where a room position is seen, in widget pixels. */
    auto on_screen = [&](float x, float y, float z) -> QPointF {
        float sx = 0.0f;
        float sy = 0.0f;
        ViewportMath::ProjectWorldToScreen(frame.scene, frame.projection, frame.viewport, x, y, z, sx, sy);
        return QPointF((qreal)sx * width() / frame.viewport[2], (qreal)sy * height() / frame.viewport[3]);
    };

    if(show_room_guide_labels_)
    {
        const GridExtents extents = GetRoomExtents();
        const float max_x = extents.width_units;
        const float max_y = extents.height_units;
        const float max_z = extents.depth_units;
        const float cx = max_x * 0.5f;
        const float cy = max_y * 0.5f;
        const float cz = max_z * 0.5f;

        /* Most useful first: one that would cover an earlier one is left out. */
        auto add = [&](const QRectF& box, const QColor& color, const QString& text) {
            for(const ViewportLabels::Label& other : labels)
            {
                if(other.box.intersects(box.adjusted(-6.0, -6.0, 6.0, 6.0)))
                {
                    return;
                }
            }
            labels.push_back({text, box, color, false});
        };
        auto add_wall = [&](float x, float y, float z, const QColor& color, const QString& text) {
            add(QRectF(metrics.boundingRect(text)).translated(on_screen(x, y, z) + QPointF(10.0, 0.0)), color, text);
        };

        const QString origin = QStringLiteral("Origin (0, 0, 0)\nFront-left floor");
        add(QRectF(metrics.boundingRect(QRect(0, 0, 220, metrics.lineSpacing() * 3), Qt::AlignLeft | Qt::AlignTop, origin))
                .translated(on_screen(0.0f, 0.0f, 0.0f) + QPointF(12.0, 10.0)),
            QColor(255, 255, 255), origin);
        add_wall(max_x, cy, cz, QColor(255, 100, 100), QStringLiteral("Right wall (X=%1)").arg((int)max_x));
        add_wall(0.0f, cy, cz, QColor(255, 100, 100), QStringLiteral("Left wall (X=0)"));
        add_wall(cx, cy, max_z, QColor(100, 255, 100), QStringLiteral("Back wall (Z=%1)").arg((int)max_z));
        add_wall(cx, cy, 0.0f, QColor(100, 255, 100), QStringLiteral("Front wall (Z=0)"));
        add_wall(cx, max_y, cz, QColor(100, 100, 255), QStringLiteral("Ceiling (Y=%1)").arg((int)max_y));
        add_wall(cx, 0.0f, cz, QColor(100, 100, 255), QStringLiteral("Floor (Y=0)"));
    }

    if(gizmo.IsActive() && gizmo.IsDragging() && gizmo.GetMode() == GIZMO_MODE_ROTATE)
    {
        const char axis = (gizmo.GetSelectedAxis() == GIZMO_AXIS_X) ? 'X' :
                          (gizmo.GetSelectedAxis() == GIZMO_AXIS_Y) ? 'Y' : 'Z';
        const QString text = QStringLiteral("Rotate %1: %2 deg%3")
                                 .arg(QString(QLatin1Char(axis)), QString::number(gizmo.GetRotateAccumDegrees(), 'f', 1),
                                      gizmo.IsRotateSnapActive() ? QStringLiteral(" | Snap 15 deg")
                                                                 : QStringLiteral(" | Hold Shift or enable Snap rotate"));
        float gx = 0.0f;
        float gy = 0.0f;
        float gz = 0.0f;
        gizmo.GetPosition(gx, gy, gz);
        labels.push_back({text,
                          QRectF(metrics.boundingRect(text)).translated(on_screen(gx, gy, gz) + QPointF(12.0, -12.0)),
                          QColor(255, 255, 255), false});
    }

    if(gizmo_mode_feedback_timer_.isActive() && !property("pluginToolStrip").toBool())
    {
        const QString text = QStringLiteral("Gizmo: %1").arg(QString::fromLatin1(GizmoModeLabel(gizmo.GetMode())));
        const QRect size = metrics.boundingRect(text);
        labels.push_back({text, QRectF(12.0, 12.0, size.width() + 24.0, size.height() + 14.0),
                          QColor(245, 245, 245), true});
    }

    labels_->SetLabels(std::move(labels));
}

float LEDViewport3D::ledPreviewPointSizeGl() const
{
    float size = 220.0f / std::max(camera_distance, 4.0f);
    return std::max(4.0f, std::min(12.0f, size));
}

void LEDViewport3D::RebuildFloorGridCache(const GridExtents& extents)
{
    const float max_x = extents.width_units;
    const float max_z = extents.depth_units;
    cached_floor_grid_max_x = max_x;
    cached_floor_grid_max_z = max_z;

    /* Floor slightly below Y=0 to avoid z-fighting the grid lines. */
    {
        std::vector<float> floor;
        floor.reserve(6 * 6);
        const float y = -0.002f;
        const float fr = 0.0f;
        const float fg = 0.8f;
        const float fb = 0.8f;
        MeshGeometry::PushQuadAsTris(floor,
                                     0.0f, y, 0.0f,
                                     max_x, y, 0.0f,
                                     max_x, y, max_z,
                                     0.0f, y, max_z,
                                     fr, fg, fb);
        renderer_.Upload(floor_fill_mesh_, Shape::Triangles, floor);
    }

    /* One line per Grid spacing; never more than a few hundred each way. */
    float step = GridStepUnits();
    while(max_x / step > 400.0f || max_z / step > 400.0f)
    {
        step *= 2.0f;
    }
    const int count_x = (int)std::floor(max_x / step + 1e-4f);
    const int count_z = (int)std::floor(max_z / step + 1e-4f);
    const int line_count = (count_x + 1) + (count_z + 1);
    std::vector<float> lines;
    lines.reserve((size_t)line_count * 2 * 6);

    for(int i = 0; i <= count_x; i++)
    {
        float r = 0.16f;
        float g = 0.22f;
        float b = 0.21f;
        if(i == 0)
        {
            r = 0.48f;
            g = 0.30f;
            b = 0.28f;
        }
        else if(i % 5 == 0)
        {
            r = 0.24f;
            g = 0.32f;
            b = 0.30f;
        }
        PushLine(lines, i * step, 0.0f, 0.0f, i * step, 0.0f, max_z, r, g, b);
    }

    for(int i = 0; i <= count_z; i++)
    {
        float r = 0.16f;
        float g = 0.22f;
        float b = 0.21f;
        if(i == 0)
        {
            r = 0.28f;
            g = 0.32f;
            b = 0.45f;
        }
        else if(i % 5 == 0)
        {
            r = 0.24f;
            g = 0.32f;
            b = 0.30f;
        }
        PushLine(lines, 0.0f, 0.0f, i * step, max_x, 0.0f, i * step, r, g, b);
    }

    renderer_.Upload(floor_grid_mesh_, Shape::Lines, lines);

    const float border_r = 0.28f;
    const float border_g = 0.40f;
    const float border_b = 0.38f;
    std::vector<float> border;
    PushLine(border, 0.0f, 0.0f, 0.0f, max_x, 0.0f, 0.0f, border_r, border_g, border_b);
    PushLine(border, max_x, 0.0f, 0.0f, max_x, 0.0f, max_z, border_r, border_g, border_b);
    PushLine(border, max_x, 0.0f, max_z, 0.0f, 0.0f, max_z, border_r, border_g, border_b);
    PushLine(border, 0.0f, 0.0f, max_z, 0.0f, 0.0f, 0.0f, border_r, border_g, border_b);
    renderer_.Upload(floor_border_mesh_, Shape::Lines, border);
}

void LEDViewport3D::DrawRoomFloor()
{
    const GridExtents extents = GetRoomExtents();
    const float max_x = extents.width_units;
    const float max_z = extents.depth_units;
    if(cached_floor_grid_max_x != max_x || cached_floor_grid_max_z != max_z || !floor_fill_mesh_.IsValid())
    {
        RebuildFloorGridCache(extents);
    }

    renderer_.Draw(floor_fill_mesh_, {Style::SeeThrough, 0.14f});
}

void LEDViewport3D::DrawRoomWalls()
{
    if(!use_manual_room_dimensions)
    {
        return;
    }

    const GridExtents extents = GetRoomExtents();
    const float max_x = extents.width_units;
    const float max_y = extents.height_units;
    const float max_z = extents.depth_units;

    if(room_boundary_cached_max_x_ != max_x || room_boundary_cached_max_y_ != max_y ||
       room_boundary_cached_max_z_ != max_z || !room_walls_mesh_.IsValid() || !room_boundary_mesh_.IsValid())
    {
        RebuildRoomShellCache(extents);
    }

    renderer_.Draw(room_walls_mesh_, {Style::SeeThrough, 0.14f});
}

void LEDViewport3D::RebuildRoomShellCache(const GridExtents& extents)
{
    const float max_x = extents.width_units;
    const float max_y = extents.height_units;
    const float max_z = extents.depth_units;

    const float wr = 0.34f;
    const float wg = 0.33f;
    const float wb = 0.32f;
    std::vector<float> walls;
    walls.reserve(5 * 6 * 6);
    MeshGeometry::PushQuadAsTris(walls,
                                 0.0f, 0.0f, 0.0f,
                                 max_x, 0.0f, 0.0f,
                                 max_x, max_y, 0.0f,
                                 0.0f, max_y, 0.0f,
                                 wr, wg, wb);
    MeshGeometry::PushQuadAsTris(walls,
                                 max_x, 0.0f, max_z,
                                 0.0f, 0.0f, max_z,
                                 0.0f, max_y, max_z,
                                 max_x, max_y, max_z,
                                 wr, wg, wb);
    MeshGeometry::PushQuadAsTris(walls,
                                 0.0f, 0.0f, max_z,
                                 0.0f, 0.0f, 0.0f,
                                 0.0f, max_y, 0.0f,
                                 0.0f, max_y, max_z,
                                 wr, wg, wb);
    MeshGeometry::PushQuadAsTris(walls,
                                 max_x, 0.0f, 0.0f,
                                 max_x, 0.0f, max_z,
                                 max_x, max_y, max_z,
                                 max_x, max_y, 0.0f,
                                 wr, wg, wb);
    MeshGeometry::PushQuadAsTris(walls,
                                 0.0f, max_y, 0.0f,
                                 max_x, max_y, 0.0f,
                                 max_x, max_y, max_z,
                                 0.0f, max_y, max_z,
                                 wr, wg, wb);
    renderer_.Upload(room_walls_mesh_, Shape::Triangles, walls);

    std::vector<float> lines;
    MeshGeometry::AppendAxisAlignedBoxEdges(lines, 0.0f, 0.0f, 0.0f, max_x, max_y, max_z, 0.0f, 0.8f, 0.8f);
    renderer_.Upload(room_boundary_mesh_, Shape::Lines, lines);

    room_boundary_cached_max_x_ = max_x;
    room_boundary_cached_max_y_ = max_y;
    room_boundary_cached_max_z_ = max_z;
}

void LEDViewport3D::DrawGrid()
{
    const GridExtents extents = GetRoomExtents();
    const float max_x = extents.width_units;
    const float max_z = extents.depth_units;

    if(cached_floor_grid_max_x != max_x || cached_floor_grid_max_z != max_z || !floor_grid_mesh_.IsValid())
    {
        RebuildFloorGridCache(extents);
    }

    renderer_.Draw(floor_grid_mesh_, {Style::Solid, 0.55f});
    renderer_.Draw(floor_border_mesh_, {Style::Solid, 0.75f});
}

void LEDViewport3D::DrawAxes()
{
    static const std::vector<float> lines = {
        0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
        3.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 3.0f, 0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
        0.0f, 0.0f, 3.0f, 0.0f, 0.0f, 1.0f,
    };
    static const std::vector<float> heads = {
        3.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
        2.7f, 0.15f, 0.0f, 1.0f, 0.0f, 0.0f,
        2.7f, -0.15f, 0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 3.0f, 0.0f, 0.0f, 1.0f, 0.0f,
        0.15f, 2.7f, 0.0f, 0.0f, 1.0f, 0.0f,
        -0.15f, 2.7f, 0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 3.0f, 0.0f, 0.0f, 1.0f,
        0.15f, 0.0f, 2.7f, 0.0f, 0.0f, 1.0f,
        -0.15f, 0.0f, 2.7f, 0.0f, 0.0f, 1.0f,
    };
    renderer_.Draw(Shape::Lines, lines, {Style::Solid, 0.85f});
    renderer_.Draw(Shape::Triangles, heads, {Style::Solid, 0.85f});
}

void LEDViewport3D::DrawRoomViewportSelection()
{
    const GridExtents extents = GetRoomExtents();
    const float max_x = extents.width_units;
    const float max_y = extents.height_units;
    const float max_z = extents.depth_units;
    const float r = 0.92f;
    const float g = 0.78f;
    const float b = 0.28f;

    std::vector<float> lines;
    MeshGeometry::AppendAxisAlignedBoxEdges(lines, 0.0f, 0.0f, 0.0f, max_x, max_y, max_z, r, g, b);
    renderer_.Draw(Shape::Lines, lines, {Style::Solid, 0.88f, 2.5f});

    std::vector<float> floor;
    MeshGeometry::PushQuadAsTris(floor, 0.0f, 0.0f, 0.0f, max_x, 0.0f, 0.0f, max_x, 0.0f, max_z, 0.0f, 0.0f, max_z,
                                 r, g, b);
    renderer_.Draw(Shape::Triangles, floor, {Style::Solid, 0.10f});
}

void LEDViewport3D::DrawEffectVolume()
{
    if(!effect_volume_active_)
    {
        return;
    }

    /* Selected volume: bright wireframe only (no face fill — a room-sized fill
       washed the LED grid cyan and lingered after remove). */
    const float sx = std::max(1e-4f, effect_volume_.transform.scale.x);
    const float sy = std::max(1e-4f, effect_volume_.transform.scale.y);
    const float sz = std::max(1e-4f, effect_volume_.transform.scale.z);
    const float wr = 0.45f;
    const float wg = 0.98f;
    const float wb = 1.0f;

    auto push_line = [&](std::vector<float>& out, float ax, float ay, float az, float bx, float by, float bz) {
        const Vector3D a = effect_volume_.LocalToWorld(ax, ay, az);
        const Vector3D b = effect_volume_.LocalToWorld(bx, by, bz);
        PushPosColor(out, a.x, a.y, a.z, wr, wg, wb);
        PushPosColor(out, b.x, b.y, b.z, wr, wg, wb);
    };

    std::vector<float> lines;
    const int shape = effect_volume_.shape;
    const int segs = 24;

    switch(shape)
    {
        case SpatialEffect3D::VOLUME_SHAPE_SPHERE:
        {
            for(int i = 0; i < segs; ++i)
            {
                const float a0 = 2.0f * (float)M_PI * ((float)i / (float)segs);
                const float a1 = 2.0f * (float)M_PI * ((float)(i + 1) / (float)segs);
                const float c0 = std::cos(a0);
                const float s0 = std::sin(a0);
                const float c1 = std::cos(a1);
                const float s1 = std::sin(a1);
                push_line(lines, sx * c0, 0.0f, sz * s0, sx * c1, 0.0f, sz * s1);
                push_line(lines, 0.0f, sy * c0, sz * s0, 0.0f, sy * c1, sz * s1);
                push_line(lines, sx * c0, sy * s0, 0.0f, sx * c1, sy * s1, 0.0f);
            }
            break;
        }
        case SpatialEffect3D::VOLUME_SHAPE_CYLINDER:
        {
            for(int i = 0; i < segs; ++i)
            {
                const float a0 = 2.0f * (float)M_PI * ((float)i / (float)segs);
                const float a1 = 2.0f * (float)M_PI * ((float)(i + 1) / (float)segs);
                const float x0 = sx * std::cos(a0);
                const float z0 = sz * std::sin(a0);
                const float x1 = sx * std::cos(a1);
                const float z1 = sz * std::sin(a1);
                push_line(lines, x0,  sy, z0, x1,  sy, z1);
                push_line(lines, x0, -sy, z0, x1, -sy, z1);
                if((i % 4) == 0)
                {
                    push_line(lines, x0, -sy, z0, x0, sy, z0);
                }
            }
            break;
        }
        case SpatialEffect3D::VOLUME_SHAPE_CONE:
        {
            for(int i = 0; i < segs; ++i)
            {
                const float a0 = 2.0f * (float)M_PI * ((float)i / (float)segs);
                const float a1 = 2.0f * (float)M_PI * ((float)(i + 1) / (float)segs);
                const float x0 = sx * std::cos(a0);
                const float z0 = sz * std::sin(a0);
                const float x1 = sx * std::cos(a1);
                const float z1 = sz * std::sin(a1);
                push_line(lines, x0, -sy, z0, x1, -sy, z1);
                if((i % 4) == 0)
                {
                    push_line(lines, 0.0f, sy, 0.0f, x0, -sy, z0);
                }
            }
            break;
        }
        case SpatialEffect3D::VOLUME_SHAPE_TETRA:
        {
            const float v[4][3] = {
                { sx,  sy, -sz},
                { sx, -sy,  sz},
                {-sx,  sy,  sz},
                {-sx, -sy, -sz}
            };
            static const int edges[6][2] = {
                {0, 1}, {0, 2}, {0, 3}, {1, 2}, {1, 3}, {2, 3}
            };
            for(int e = 0; e < 6; ++e)
            {
                const float* a = v[edges[e][0]];
                const float* b = v[edges[e][1]];
                push_line(lines, a[0], a[1], a[2], b[0], b[1], b[2]);
            }
            break;
        }
        case SpatialEffect3D::VOLUME_SHAPE_BOX:
        default:
        {
            /* Always draw the true local OBB (what the effect is cut off to).
               Clipping to room∩AABB shifted the wireframe off the effect origin. */
            Vector3D corners[8];
            effect_volume_.GetCorners(corners);
            static const int edges[12][2] = {
                {0, 1}, {2, 3}, {4, 5}, {6, 7},
                {0, 2}, {1, 3}, {4, 6}, {5, 7},
                {0, 4}, {1, 5}, {2, 6}, {3, 7}
            };
            lines.reserve(12 * 2 * 6);
            for(int e = 0; e < 12; ++e)
            {
                const Vector3D& a = corners[edges[e][0]];
                const Vector3D& c = corners[edges[e][1]];
                PushPosColor(lines, a.x, a.y, a.z, wr, wg, wb);
                PushPosColor(lines, c.x, c.y, c.z, wr, wg, wb);
            }
            break;
        }
    }

    renderer_.Draw(Shape::Lines, lines, {Style::Solid, 0.92f, 2.4f});
}

void LEDViewport3D::DrawRoomBoundary()
{
    if(!use_manual_room_dimensions)
    {
        return;
    }

    const GridExtents extents = GetRoomExtents();
    const float max_x = extents.width_units;
    const float max_y = extents.height_units;
    const float max_z = extents.depth_units;

    if(room_boundary_cached_max_x_ != max_x || room_boundary_cached_max_y_ != max_y ||
       room_boundary_cached_max_z_ != max_z || !room_boundary_mesh_.IsValid())
    {
        RebuildRoomShellCache(extents);
    }

    renderer_.Draw(room_boundary_mesh_, {Style::Solid});
}

