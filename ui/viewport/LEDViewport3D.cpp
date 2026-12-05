// SPDX-License-Identifier: GPL-2.0-or-later

#include <QHideEvent>
#include <QShowEvent>
#include <QEvent>
#include <QNativeGestureEvent>
#include <QTimer>
#include <QDateTime>
#include <QSurfaceFormat>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>

#include <cmath>
#include <cfloat>
#include <algorithm>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "QtCompat.h"
#include "LEDViewport3D.h"
#include "LEDViewport3D_Internal.h"
#include "ControllerLayout3D.h"
#include "Geometry3DUtils.h"
#include "viewport/ViewportGLFormat.h"
#include "SpatialOffscreenGlPool.h"
#include "VirtualReferencePoint3D.h"
#include "ScreenCaptureManager.h"
#include "PluginLog.h"
#include "viewport/ViewportMath.h"
#include "viewport/ViewportShaders.h"

#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif

bool LEDViewport3D::ensureGlCurrent() const
{
    if(!isValid())
    {
        return false;
    }
    QOpenGLContext* ctx = context();
    if(!ctx || !ctx->isValid())
    {
        return false;
    }
    const_cast<LEDViewport3D*>(this)->makeCurrent();
    return true;
}

LEDViewport3D::LEDViewport3D(QWidget *parent)
    : QOpenGLWidget(parent)
    , controller_transforms(nullptr)
    , selected_controller_idx(-1)
    , grid_x(10)
    , grid_y(10)
    , grid_z(10)
    , grid_snap_enabled(false)
    , grid_scale_mm(10.0f)
    , room_width(1000.0f)
    , room_depth(1000.0f)
    , room_height(1000.0f)
    , use_manual_room_dimensions(true)
    , reference_points(nullptr)
    , display_planes(nullptr)
    , selected_display_plane_idx(-1)
    , selected_ref_point_idx(-1)
    , show_screen_preview(false)
    , show_calibration_pattern(false)
    , show_room_grid_overlay(false)
    , room_grid_brightness(1.0f)
    , room_grid_point_size(3.0f)
    , room_grid_step(4)
    , room_grid_overlay_last_nx(-1)
    , room_grid_overlay_last_ny(-1)
    , room_grid_overlay_last_nz(-1)
    , room_grid_overlay_last_step(-1)
    , room_grid_overlay_use_bounds(false)
    , room_grid_overlay_min_x(0), room_grid_overlay_max_x(0)
    , room_grid_overlay_min_y(0), room_grid_overlay_max_y(0)
    , room_grid_overlay_min_z(0), room_grid_overlay_max_z(0)
    , screen_preview_refresh_timer(nullptr)
    , camera_distance(20.0f)
    , camera_yaw(45.0f)
    , camera_pitch(30.0f)
    , camera_target_x(0.0f)
    , camera_target_y(0.0f)
    , camera_target_z(0.0f)
    , dragging_rotate(false)
    , dragging_pan(false)
    , dragging_grab(false)
    , dragging_room_turntable(false)
    , room_viewport_selected_(false)
    , room_turntable_yaw_deg(0.0f)
    , room_turntable_pitch_deg(0.0f)
    , last_gizmo_hover_axis(GIZMO_AXIS_NONE)
    , cached_floor_grid_max_x(-1.0f)
    , cached_floor_grid_max_z(-1.0f)
{
    ViewportGLFormat::ApplyToWidget(this);
    QSurfaceFormat fmt = format();
    fmt.setSwapInterval(1);
    setFormat(fmt);
    setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setToolTip(QStringLiteral(
        "Left: select / gizmo · Middle-drag or Shift+right-drag: pan · Right-drag: orbit · Wheel: zoom\n"
        "W move · E rotate · R scale · Y skew · T freeroam · Q toggle grid snap\n"
        "Delete / Backspace: remove controller from view · F: frame selection · Home: reset camera\n"
        "Right-click (no drag) on a selection: context menu"));

    gizmo_mode_feedback_timer_.setSingleShot(true);
    connect(&gizmo_mode_feedback_timer_, &QTimer::timeout, this, [this]()
    {
        update();
    });
}

LEDViewport3D::~LEDViewport3D()
{
    SpatialOffscreenGlPool::clearHostMakeCurrent(this);
    if(screen_preview_refresh_timer)
    {
        screen_preview_refresh_timer->stop();
        delete screen_preview_refresh_timer;
        screen_preview_refresh_timer = nullptr;
    }
    if(ensureGlCurrent())
    {
        destroyViewportGlResources();
        for(std::pair<const std::string, DisplayPlaneTexSet>& entry : display_plane_textures)
        {
            deleteDisplayPlaneTexSet(entry.second);
        }
        doneCurrent();
    }
    display_plane_textures.clear();
    display_plane_tex_upload_state.clear();
}

bool LEDViewport3D::PlaneWantsScreenPreview(DisplayPlane3D* plane) const
{
    if(!plane)
    {
        return false;
    }
    if(per_plane_preview_query)
    {
        return per_plane_preview_query(plane->GetName());
    }
    return show_screen_preview;
}

bool LEDViewport3D::PlaneWantsCalibrationPattern(DisplayPlane3D* plane) const
{
    if(!plane)
    {
        return false;
    }
    if(per_plane_calibration_pattern_query)
    {
        return per_plane_calibration_pattern_query(plane->GetName());
    }
    return show_calibration_pattern;
}

bool LEDViewport3D::AnyDisplayPlaneWantsScreenPreview() const
{
    if(!per_plane_preview_query)
    {
        return show_screen_preview;
    }
    if(!display_planes)
    {
        return false;
    }
    for(const std::unique_ptr<DisplayPlane3D>& plane_ptr : *display_planes)
    {
        DisplayPlane3D* plane = plane_ptr.get();
        if(!plane)
        {
            continue;
        }
        if(per_plane_preview_query(plane->GetName()))
        {
            return true;
        }
    }
    return false;
}

void LEDViewport3D::SetShowScreenPreview(bool show)
{
    if(show_screen_preview == show)
    {
        return;
    }
    show_screen_preview = show;
    SyncScreenPreviewTimer();
    update();
}

void LEDViewport3D::SetEffectRenderOwnsScreenPreviewUploads(bool owns)
{
    if(effect_render_owns_preview_uploads_ == owns)
    {
        return;
    }
    effect_render_owns_preview_uploads_ = owns;
    SyncScreenPreviewTimer();
}

void LEDViewport3D::SyncScreenPreviewTimer()
{
    if(!viewport_paint_enabled_ || effect_render_owns_preview_uploads_)
    {
        if(screen_preview_refresh_timer && screen_preview_refresh_timer->isActive())
        {
            screen_preview_refresh_timer->stop();
        }
        return;
    }

    const bool wants_preview = AnyDisplayPlaneWantsScreenPreview();
    if(wants_preview)
    {
        if(!screen_preview_refresh_timer)
        {
            screen_preview_refresh_timer = new QTimer(this);
            connect(screen_preview_refresh_timer, &QTimer::timeout, this, [this]() {
                if(!viewport_paint_enabled_ || effect_render_owns_preview_uploads_)
                {
                    return;
                }
                makeCurrent();
                if(isValid())
                {
                    UpdateDisplayPlaneTextures();
                }
                doneCurrent();
                if(screen_preview_tick_cb)
                {
                    screen_preview_tick_cb();
                }
                update();
            });
        }
        if(!screen_preview_refresh_timer->isActive())
        {
            screen_preview_refresh_timer->start(OpenRGB3DUi::kScreenPreviewTimerIntervalMs);
        }
    }
    else
    {
        if(screen_preview_refresh_timer)
        {
            screen_preview_refresh_timer->stop();
    }
        if(!display_plane_textures.empty())
        {
            makeCurrent();
            if(isValid())
            {
                ClearDisplayPlaneTextures();
            }
            doneCurrent();
        }
    }
}

void LEDViewport3D::SetPerPlanePreviewQuery(PerPlaneFlagQuery preview_query, PerPlaneFlagQuery calibration_pattern_query)
{
    per_plane_preview_query = std::move(preview_query);
    per_plane_calibration_pattern_query = std::move(calibration_pattern_query);
    SyncScreenPreviewTimer();
    update();
}

void LEDViewport3D::SetGridScaleMM(float mm_per_unit)
{
    const float next_scale = (mm_per_unit > 0.001f) ? mm_per_unit : 10.0f;
    if(std::fabs(next_scale - grid_scale_mm) > 0.0001f)
    {
        grid_scale_mm = next_scale;
        cached_floor_grid_max_x = -1.0f;   /* grid line spacing in units changed */
    }
}

void LEDViewport3D::SetGridLineSpacingMM(float mm)
{
    grid_line_mm_ = std::max(0.1f, mm);
    cached_floor_grid_max_x = -1.0f;   /* rebuild the floor grid */
    gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
    update();
}

float LEDViewport3D::GridStepUnits() const
{
    return std::max(0.01f, grid_line_mm_ / std::max(0.001f, grid_scale_mm));
}

void LEDViewport3D::SetControllerTransforms(std::vector<std::unique_ptr<ControllerTransform>>* transforms)
{
    controller_transforms = transforms;

    if(!controller_transforms)
    {
        selected_controller_idx = -1;
        selected_controller_indices.clear();
        gizmo.SetTarget(static_cast<DisplayPlane3D*>(nullptr));
        update();
        return;
    }

    const int controller_count = (int)controller_transforms->size();
    if(selected_controller_idx >= controller_count)
    {
        selected_controller_idx = -1;
    }
    if(selected_controller_idx >= 0)
    {
        ControllerTransform* selected = (*controller_transforms)[selected_controller_idx].get();
        if(!selected || selected->hidden_by_virtual)
        {
            selected_controller_idx = -1;
        }
    }

    std::vector<int> valid_selected_indices;
    valid_selected_indices.reserve(selected_controller_indices.size());
    for(int idx : selected_controller_indices)
    {
        if(idx < 0 || idx >= controller_count)
        {
            continue;
        }
        ControllerTransform* selected = (*controller_transforms)[idx].get();
        if(!selected || selected->hidden_by_virtual)
        {
            continue;
        }
        valid_selected_indices.push_back(idx);
    }
    selected_controller_indices.swap(valid_selected_indices);

    UpdateGizmoPosition();

    update();
}

void LEDViewport3D::SelectController(int index)
{
    if(controller_transforms && index >= 0 && index < (int)controller_transforms->size())
    {
        ControllerTransform* ctrl = (*controller_transforms)[index].get();
        if(ctrl && ctrl->hidden_by_virtual)
        {
            selected_controller_idx = -1;
            return;
        }

        deselectRoomViewport();
        gizmo.CancelDrag();
        effect_volume_active_ = false;
        effect_volume_grid_.reset();
        selected_display_plane_idx = -1;
        selected_scene_prop_idx_ = -1;
        selected_ref_point_idx = -1;
        selected_controller_idx = index;

        if(!IsControllerSelected(index))
        {
            AddControllerToSelection(index);
        }

        gizmo.SetTarget(ctrl);
        gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
        UpdateGizmoPosition();

        update();
    }
}

void LEDViewport3D::SelectReferencePoint(int index)
{
    if(index < 0)
    {
        selected_ref_point_idx = -1;
        gizmo.SetTarget(static_cast<DisplayPlane3D*>(nullptr));
        update();
        return;
    }

    if(reference_points && index >= 0 && index < (int)reference_points->size())
    {
        deselectRoomViewport();
        gizmo.CancelDrag();
        effect_volume_active_ = false;
        effect_volume_grid_.reset();
        selected_controller_indices.clear();
        selected_controller_idx = -1;
        selected_display_plane_idx = -1;
        selected_scene_prop_idx_ = -1;
        selected_ref_point_idx = index;

        VirtualReferencePoint3D* ref_point = (*reference_points)[index].get();
        gizmo.SetTarget(ref_point);
        gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
        UpdateGizmoPosition();

        update();
    }
}

void LEDViewport3D::SetViewportPaintingEnabled(bool enabled)
{
    if(viewport_paint_enabled_ == enabled)
    {
        return;
    }
    viewport_paint_enabled_ = enabled;
    SyncScreenPreviewTimer();
    if(enabled)
    {
        update();
        emit ViewportPaintingResumed();
    }
}

void LEDViewport3D::UpdateColors()
{
    if(!viewport_paint_enabled_)
    {
        return;
    }
    /* About 30 redraws a second is plenty to watch effects by. Each redraw shares the window
       thread with the effect loop (and waits on a GPU a game keeps busy), so drawing at the
       full effect rate took time away from the LEDs. */
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 since = now - colors_redraw_last_ms_;
    if(since >= kColorsRedrawGapMs || since < 0)
    {
        colors_redraw_last_ms_ = now;
        update();
        return;
    }
    if(colors_redraw_pending_)
    {
        return;
    }
    colors_redraw_pending_ = true;
    QTimer::singleShot((int)(kColorsRedrawGapMs - since), this, [this]() {
        colors_redraw_pending_ = false;
        colors_redraw_last_ms_ = QDateTime::currentMSecsSinceEpoch();
        update();
    });
}

bool LEDViewport3D::FocusSelectionInView()
{
    float focus_x = camera_target_x;
    float focus_y = camera_target_y;
    float focus_z = camera_target_z;
    float span_units = 2.0f;

    if(display_planes && selected_display_plane_idx >= 0 &&
       selected_display_plane_idx < (int)display_planes->size())
    {
        DisplayPlane3D* plane = (*display_planes)[selected_display_plane_idx].get();
        if(plane)
        {
            const Transform3D& t = plane->GetTransform();
            focus_x = t.position.x;
            focus_y = t.position.y;
            focus_z = t.position.z;
            const float w = MMToGridUnits(plane->GetWidthMM(), grid_scale_mm);
            const float h = MMToGridUnits(plane->GetHeightMM(), grid_scale_mm);
            span_units = std::max(w, h) * 1.25f;
        }
    }
    else if(reference_points && selected_ref_point_idx >= 0 &&
       selected_ref_point_idx < (int)reference_points->size())
    {
        VirtualReferencePoint3D* ref_point = (*reference_points)[selected_ref_point_idx].get();
        if(ref_point)
        {
            const Vector3D pos = ref_point->GetPosition();
            focus_x = pos.x;
            focus_y = pos.y;
            focus_z = pos.z;
            span_units = 1.5f;
        }
    }
    else if(controller_transforms && selected_controller_idx >= 0 &&
       selected_controller_idx < (int)controller_transforms->size())
    {
        ControllerTransform* ctrl = (*controller_transforms)[selected_controller_idx].get();
        if(ctrl && !ctrl->hidden_by_virtual)
        {
            const Vector3D center = GetControllerCenter(ctrl);
            focus_x = center.x;
            focus_y = center.y;
            focus_z = center.z;

            const Vector3D size = GetControllerSize(ctrl);
            const float sx = size.x * std::max(ctrl->transform.scale.x, 0.001f);
            const float sy = size.y * std::max(ctrl->transform.scale.y, 0.001f);
            const float sz = size.z * std::max(ctrl->transform.scale.z, 0.001f);
            span_units = std::max(sx, std::max(sy, sz)) * 2.2f;
        }
    }
    else if(scene_props_ && selected_scene_prop_idx_ >= 0 &&
            selected_scene_prop_idx_ < (int)scene_props_->size())
    {
        SceneProp3D* prop = (*scene_props_)[(size_t)selected_scene_prop_idx_].get();
        if(prop)
        {
            const Transform3D& t = prop->GetTransform();
            focus_x = t.position.x;
            focus_y = t.position.y;
            focus_z = t.position.z;
            const float w = MMToGridUnits(prop->GetWidthMM(), grid_scale_mm)
                            * std::max(t.scale.x, 0.001f);
            const float h = MMToGridUnits(prop->GetHeightMM(), grid_scale_mm)
                            * std::max(t.scale.y, 0.001f);
            const float d = MMToGridUnits(prop->GetDepthMM(), grid_scale_mm)
                            * std::max(t.scale.z, 0.001f);
            span_units = std::max(w, std::max(h, d)) * 1.25f;
        }
    }
    else
    {
        if(room_viewport_selected_)
        {
            const GridExtents extents = GetRoomExtents();
            focus_x = extents.width_units * 0.5f;
            focus_y = extents.height_units * 0.5f;
            focus_z = extents.depth_units * 0.5f;
            span_units = std::max(extents.width_units, std::max(extents.height_units, extents.depth_units)) * 1.1f;
        }
        else
        {
            return false;
        }
    }

    span_units = std::max(span_units, 1.5f);
    camera_target_x = focus_x;
    camera_target_y = focus_y;
    camera_target_z = focus_z;

    const float fov_rad = 45.0f * (float)M_PI / 180.0f;
    float distance = (span_units * 0.55f) / tanf(fov_rad * 0.5f);
    distance = std::max(2.0f, std::min(50000.0f, distance));
    camera_distance = distance;
    camera_yaw = 45.0f;
    camera_pitch = 30.0f;
    update();
    return true;
}

void LEDViewport3D::UploadDisplayPlaneCaptureTexturesDuringEffectTick()
{
    if(!viewport_paint_enabled_ || !AnyDisplayPlaneWantsScreenPreview())
    {
        return;
    }
    makeCurrent();
    if(isValid())
    {
        UpdateDisplayPlaneTextures();
    }
    doneCurrent();
}

void LEDViewport3D::SetGridDimensions(int x, int y, int z)
{
    grid_x = x;
    grid_y = y;
    grid_z = z;
    cached_floor_grid_max_x = -1.0f;
    update();
}

void LEDViewport3D::SetRotateSnapEnabled(bool enabled)
{
    rotate_snap_enabled_ = enabled;
    gizmo.SetRotateSnapEnabled(enabled);
}

void LEDViewport3D::SetGridSnapEnabled(bool enabled)
{
    grid_snap_enabled = enabled;
}

void LEDViewport3D::SetRoomDimensions(float width, float depth, float height, bool use_manual)
{
    room_width = width;
    room_depth = depth;
    room_height = height;
    use_manual_room_dimensions = use_manual;
    cached_floor_grid_max_x = -1.0f;
    update();
}

void LEDViewport3D::UpdateGizmoPosition()
{
    if(effect_volume_active_)
    {
        gizmo.SetTarget(&effect_volume_);
        gizmo.SetPosition(effect_volume_.transform.position.x,
                          effect_volume_.transform.position.y,
                          effect_volume_.transform.position.z);
        return;
    }

    if(scene_props_ && selected_scene_prop_idx_ >= 0 &&
       selected_scene_prop_idx_ < (int)scene_props_->size())
    {
        SceneProp3D* prop = (*scene_props_)[(size_t)selected_scene_prop_idx_].get();
        if(prop)
        {
            Transform3D& transform = prop->GetTransform();
            gizmo.SetTarget(prop);
            gizmo.SetPosition(transform.position.x,
                              transform.position.y,
                              transform.position.z);
            return;
        }
    }

    if(display_planes && selected_display_plane_idx >= 0 &&
       selected_display_plane_idx < (int)display_planes->size())
    {
        DisplayPlane3D* plane = (*display_planes)[selected_display_plane_idx].get();
        if(plane)
        {
            Transform3D& transform = plane->GetTransform();
            gizmo.SetTarget(plane);
            gizmo.SetPosition(transform.position.x,
                              transform.position.y,
                              transform.position.z);
                return;
            }
        }

    if(reference_points && selected_ref_point_idx >= 0 &&
       selected_ref_point_idx < (int)reference_points->size())
    {
        VirtualReferencePoint3D* ref_point = (*reference_points)[selected_ref_point_idx].get();
        if(ref_point)
        {
            Vector3D pos = ref_point->GetPosition();
                gizmo.SetTarget(ref_point);
            gizmo.SetPosition(pos.x, pos.y, pos.z);
            return;
        }
    }

    if(controller_transforms && selected_controller_idx >= 0 &&
       selected_controller_idx < (int)controller_transforms->size())
    {
        ControllerTransform* ctrl = (*controller_transforms)[selected_controller_idx].get();
        if(ctrl && !ctrl->hidden_by_virtual)
        {
                        gizmo.SetTarget(ctrl);
            gizmo.SetPosition(ctrl->transform.position.x,
                              ctrl->transform.position.y,
                              ctrl->transform.position.z);
                return;
            }
        }

    gizmo.SetTarget(static_cast<DisplayPlane3D*>(nullptr));
}

bool LEDViewport3D::IsGizmoDragging() const
{
    return gizmo.IsDragging();
}

void LEDViewport3D::emitGizmoDragCompleted()
{
    if(effect_volume_active_)
    {
        emit EffectVolumeChanged(effect_volume_.stack_index);
        return;
    }
    if(selected_controller_idx >= 0 && controller_transforms &&
       selected_controller_idx < (int)controller_transforms->size())
    {
        ControllerTransform* ctrl = (*controller_transforms)[selected_controller_idx].get();
        if(ctrl)
        {
            emit ControllerPositionChanged(selected_controller_idx,
                                           ctrl->transform.position.x,
                                           ctrl->transform.position.y,
                                           ctrl->transform.position.z);
            emit ControllerRotationChanged(selected_controller_idx,
                                           ctrl->transform.rotation.x,
                                           ctrl->transform.rotation.y,
                                           ctrl->transform.rotation.z);
        }
    }
    else if(selected_ref_point_idx >= 0 && reference_points &&
            selected_ref_point_idx < (int)reference_points->size())
    {
        VirtualReferencePoint3D* ref_point = (*reference_points)[selected_ref_point_idx].get();
        if(ref_point)
        {
            const Vector3D pos = ref_point->GetPosition();
            emit ReferencePointPositionChanged(selected_ref_point_idx, pos.x, pos.y, pos.z);
        }
    }
    else if(display_planes && selected_display_plane_idx >= 0 &&
            selected_display_plane_idx < (int)display_planes->size())
    {
        DisplayPlane3D* plane = (*display_planes)[selected_display_plane_idx].get();
        if(plane)
        {
            const Transform3D& transform = plane->GetTransform();
            emit DisplayPlanePositionChanged(selected_display_plane_idx,
                                             transform.position.x,
                                             transform.position.y,
                                             transform.position.z);
            emit DisplayPlaneRotationChanged(selected_display_plane_idx,
                                             transform.rotation.x,
                                             transform.rotation.y,
                                             transform.rotation.z);
        }
    }
    else if(scene_props_ && selected_scene_prop_idx_ >= 0 &&
            selected_scene_prop_idx_ < (int)scene_props_->size())
    {
        SceneProp3D* prop = (*scene_props_)[(size_t)selected_scene_prop_idx_].get();
        if(prop)
        {
            const Transform3D& transform = prop->GetTransform();
            emit ScenePropPositionChanged(selected_scene_prop_idx_,
                                          transform.position.x,
                                          transform.position.y,
                                          transform.position.z);
            emit ScenePropRotationChanged(selected_scene_prop_idx_,
                                          transform.rotation.x,
                                          transform.rotation.y,
                                          transform.rotation.z);
        }
    }
}

void LEDViewport3D::NotifyControllerTransformChanged()
{
    if(!controller_transforms)
    {
        return;
    }
    if(selected_controller_idx >= 0 && selected_controller_idx < (int)controller_transforms->size())
    {
        ControllerTransform* ctrl = (*controller_transforms)[selected_controller_idx].get();
        if(ctrl && !ctrl->hidden_by_virtual)
        {
            ControllerLayout3D::MarkWorldPositionsDirty(ctrl);
        }
    }

    UpdateGizmoPosition();
    update();
}

void LEDViewport3D::initializeGL()
{
    initializeOpenGLFunctions();
    if(QOpenGLExtraFunctions* xf = context() ? context()->extraFunctions() : nullptr)
    {
        xf->initializeOpenGLFunctions();
    }

    {
        const QSurfaceFormat req = format();
        const char* gl_version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        const char* gl_renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
        const char* gl_vendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
        const char* profile =
            (req.profile() == QSurfaceFormat::CoreProfile) ? "Core" :
            (req.profile() == QSurfaceFormat::CompatibilityProfile) ? "Compatibility" : "NoProfile";
        LOG_INFO("[3DSpatial] Viewport GL requested %d.%d %s; GL_VERSION=\"%s\" GL_RENDERER=\"%s\" GL_VENDOR=\"%s\"",
                 req.majorVersion(),
                 req.minorVersion(),
                 profile,
                 gl_version ? gl_version : "(null)",
                 gl_renderer ? gl_renderer : "(null)",
                 gl_vendor ? gl_vendor : "(null)");
    }

    SpatialOffscreenGlPool::setHostMakeCurrent(
        [](void* user) {
            LEDViewport3D* viewport = static_cast<LEDViewport3D*>(user);
            if(viewport && viewport->isValid())
            {
                viewport->makeCurrent();
            }
        },
        this,
        context());
    SpatialOffscreenGlPool::notifyHostContextReady();
    /* Idle overlay bake before initializeGL soft-fails (Host GL not ready). Retry once share is up. */
    emit HostGlContextReady();

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);

    /* Context may have been recreated; old VAO/VBO/texture names are invalid. */
    abandonViewportGlHandles();
    initViewportShaderPrograms();
}

void LEDViewport3D::initViewportShaderPrograms()
{
    viewport_shader_programs_ok_ = false;

    QString err;
    auto compile_one = [&](const char* name, bool (*fn)(GlProgram&, QString*), GlProgram& prog) -> bool {
        err.clear();
        if(!fn(prog, &err))
        {
            LOG_WARNING("[3DSpatial] Viewport shader %s failed: %s",
                        name,
                        err.isEmpty() ? "(no log)" : err.toUtf8().constData());
            return false;
        }
        LOG_INFO("[3DSpatial] Viewport shader %s linked (program %u)", name, prog.Id());
        return true;
    };

    const bool ok_color = compile_one("unlit_color", &ViewportShaders::CompileUnlitColor, gl_prog_unlit_color_);
    const bool ok_point = compile_one("unlit_point", &ViewportShaders::CompileUnlitPoint, gl_prog_unlit_point_);
    const bool ok_tex = compile_one("textured_unlit", &ViewportShaders::CompileTexturedUnlit, gl_prog_textured_unlit_);
    const bool ok_atlas = compile_one("volume_atlas_point", &ViewportShaders::CompileVolumeAtlasPoint,
                                      gl_prog_volume_atlas_point_);
    /* Optional: Real light overlay falls back to the effect field when this fails. */
    compile_one("real_light_point", &ViewportShaders::CompileRealLightPoint, gl_prog_real_light_point_);
    viewport_shader_programs_ok_ = ok_color && ok_point && ok_tex && ok_atlas;
    if(viewport_shader_programs_ok_)
    {
        LOG_INFO("[3DSpatial] Viewport GLSL 410 programs ready");
    }
}

void LEDViewport3D::destroyViewportGlResources()
{
    releaseOwnedOverlayAtlasTextures();
    gpu_room_grid_overlay_layers_.clear();
    pending_overlay_layers_.clear();
    overlay_layers_dirty_ = false;
    floor_fill_batch_.Destroy();
    floor_grid_batch_.Destroy();
    floor_border_batch_.Destroy();
    room_sel_lines_batch_.Destroy();
    room_sel_fill_batch_.Destroy();
    axes_lines_batch_.Destroy();
    axes_heads_batch_.Destroy();
    room_boundary_batch_.Destroy();
    room_walls_batch_.Destroy();
    controller_faces_batch_.Destroy();
    controller_edges_batch_.Destroy();
    controller_leds_batch_.Destroy();
    controller_indicator_batch_.Destroy();
    releaseControllerDrawCache(true);
    room_grid_overlay_batch_.Destroy();
    display_plane_batch_.Destroy();
    scene_prop_faces_batch_.Destroy();
    scene_prop_edges_batch_.Destroy();
    for(std::pair<const int, ScenePropMeshGpu>& kv : scene_prop_mesh_gpu_)
    {
        if(kv.second.batch)
        {
            kv.second.batch->Destroy();
        }
    }
    scene_prop_mesh_gpu_.clear();
    for(MeshBatch& batch : gizmo_line_batches_)
    {
        batch.Destroy();
    }
    gizmo_tris_batch_.Destroy();
    room_boundary_cached_max_x_ = -1.0f;
    room_boundary_cached_max_y_ = -1.0f;
    room_boundary_cached_max_z_ = -1.0f;
    gl_prog_unlit_color_.Destroy();
    gl_prog_unlit_point_.Destroy();
    gl_prog_textured_unlit_.Destroy();
    gl_prog_volume_atlas_point_.Destroy();
    gl_prog_real_light_point_.Destroy();
    for(int t = 0; t < kRealLightTexTurns; t++)
    {
        if(real_light_tex_[t] != 0)
        {
            GLuint id = real_light_tex_[t];
            glDeleteTextures(1, &id);
            real_light_tex_[t] = 0;
        }
        real_light_tex_rows_[t] = 0;
    }
    real_light_uploaded_.clear();
    viewport_shader_programs_ok_ = false;
}

void LEDViewport3D::abandonViewportGlHandles()
{
    /* Context is going away — drop IDs without glDelete. */
    overlay_tex_pool_.clear();
    for(int t = 0; t < kRealLightTexTurns; t++)
    {
        real_light_tex_[t] = 0;
        real_light_tex_rows_[t] = 0;
    }
    real_light_uploaded_.clear();
    gpu_room_grid_overlay_layers_.clear();
    pending_overlay_layers_.clear();
    overlay_layers_dirty_ = false;
    floor_fill_batch_.Abandon();
    floor_grid_batch_.Abandon();
    floor_border_batch_.Abandon();
    room_sel_lines_batch_.Abandon();
    room_sel_fill_batch_.Abandon();
    axes_lines_batch_.Abandon();
    axes_heads_batch_.Abandon();
    room_boundary_batch_.Abandon();
    room_walls_batch_.Abandon();
    controller_faces_batch_.Abandon();
    controller_edges_batch_.Abandon();
    controller_leds_batch_.Abandon();
    controller_indicator_batch_.Abandon();
    releaseControllerDrawCache(false);
    room_grid_overlay_batch_.Abandon();
    display_plane_batch_.Abandon();
    scene_prop_faces_batch_.Abandon();
    scene_prop_edges_batch_.Abandon();
    for(std::pair<const int, ScenePropMeshGpu>& kv : scene_prop_mesh_gpu_)
    {
        if(kv.second.batch)
        {
            kv.second.batch->Abandon();
        }
    }
    scene_prop_mesh_gpu_.clear();
    for(MeshBatch& batch : gizmo_line_batches_)
    {
        batch.Abandon();
    }
    gizmo_tris_batch_.Abandon();
    room_boundary_cached_max_x_ = -1.0f;
    room_boundary_cached_max_y_ = -1.0f;
    room_boundary_cached_max_z_ = -1.0f;
    display_plane_textures.clear();
    display_plane_tex_upload_state.clear();
    gl_prog_unlit_color_.Destroy();
    gl_prog_unlit_point_.Destroy();
    gl_prog_textured_unlit_.Destroy();
    gl_prog_volume_atlas_point_.Destroy();
    gl_prog_real_light_point_.Destroy();
    viewport_shader_programs_ok_ = false;
}

void LEDViewport3D::hideEvent(QHideEvent* event)
{
    QOpenGLWidget::hideEvent(event);
    viewport_paint_enabled_ = false;
    SyncScreenPreviewTimer(); /* the 50 ms preview timer kept waking while hidden */
}

void LEDViewport3D::showEvent(QShowEvent* event)
{
    QOpenGLWidget::showEvent(event);
    const bool was_frozen = !viewport_paint_enabled_;
    viewport_paint_enabled_ = true;
    SyncScreenPreviewTimer();
    update();
    if(was_frozen)
    {
        emit ViewportPaintingResumed();
    }
}

void LEDViewport3D::update()
{
    if(!viewport_paint_enabled_)
    {
        return;
    }
    QOpenGLWidget::update();
}

int LEDViewport3D::viewportFramebufferWidth(int logical_w) const
{
    const qreal dpr = devicePixelRatioF();
    return std::max(1, qRound((qreal)std::max(1, logical_w) * dpr));
}

int LEDViewport3D::viewportFramebufferHeight(int logical_h) const
{
    const qreal dpr = devicePixelRatioF();
    return std::max(1, qRound((qreal)std::max(1, logical_h) * dpr));
}

void LEDViewport3D::resizeGL(int w, int h)
{
    if(h == 0)
    {
        h = 1;
    }
    if(w == 0)
    {
        w = 1;
    }

    const int fb_w = viewportFramebufferWidth(w);
    const int fb_h = viewportFramebufferHeight(h);

    glViewport(0, 0, fb_w, fb_h);
    gizmo.SetViewportSize(fb_w, fb_h, devicePixelRatioF());
}

bool LEDViewport3D::event(QEvent* event)
{
    /* Trackpad pinch (macOS; some Linux touchpads): zoom like the wheel. */
    if(event->type() == QEvent::NativeGesture)
    {
        const QNativeGestureEvent* gesture = static_cast<QNativeGestureEvent*>(event);
        if(gesture->gestureType() == Qt::ZoomNativeGesture)
        {
            camera_distance *= std::clamp(1.0f - (float)gesture->value(), 0.5f, 2.0f);
            camera_distance = std::clamp(camera_distance, 1.0f, 50000.0f);
            pick_matrices_valid_ = false;
            update();
            return true;
        }
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    if(event->type() == QEvent::DevicePixelRatioChange)
    {
        if(isValid())
        {
            makeCurrent();
            resizeGL(width(), height());
            doneCurrent();
        }
        update();
    }
#endif
    return QOpenGLWidget::event(event);
}

GridExtents LEDViewport3D::GetRoomExtents() const
{
    ManualRoomSettings settings = MakeManualRoomSettings(use_manual_room_dimensions,
                                                         room_width,
                                                         room_height,
                                                         room_depth);
    GridDimensionDefaults defaults = MakeGridDefaults(grid_x, grid_y, grid_z);
    return ResolveGridExtents(settings, grid_scale_mm, defaults);
}

Vector3D LEDViewport3D::TransformLocalToWorld(const Vector3D& local_pos, const Transform3D& transform)
{
    Vector3D scaled = {
        local_pos.x * transform.scale.x,
        local_pos.y * transform.scale.y,
        local_pos.z * transform.scale.z
    };

    Vector3D rotated = scaled;

    float rx = transform.rotation.x * M_PI / 180.0f;
    float ry = transform.rotation.y * M_PI / 180.0f;
    float rz = transform.rotation.z * M_PI / 180.0f;

    float temp_y = rotated.y * cosf(rx) - rotated.z * sinf(rx);
    float temp_z = rotated.y * sinf(rx) + rotated.z * cosf(rx);
    rotated.y = temp_y;
    rotated.z = temp_z;

    float temp_x = rotated.x * cosf(ry) + rotated.z * sinf(ry);
    temp_z = -rotated.x * sinf(ry) + rotated.z * cosf(ry);
    rotated.x = temp_x;
    rotated.z = temp_z;

    temp_x = rotated.x * cosf(rz) - rotated.y * sinf(rz);
    temp_y = rotated.x * sinf(rz) + rotated.y * cosf(rz);
    rotated.x = temp_x;
    rotated.y = temp_y;

    Vector3D world = {
        rotated.x + transform.position.x,
        rotated.y + transform.position.y,
        rotated.z + transform.position.z
    };

    return world;
}

void LEDViewport3D::AddControllerToSelection(int index)
{
    if(index < 0 || !controller_transforms || index >= (int)controller_transforms->size())
    {
        return;
    }

    for(unsigned int i = 0; i < selected_controller_indices.size(); i++)
    {
        if(selected_controller_indices[i] == index)
        {
            return;
        }
    }

    selected_controller_indices.push_back(index);
    selected_controller_idx = index;
}

void LEDViewport3D::RemoveControllerFromSelection(int index)
{
    std::vector<int>::iterator it = std::find(selected_controller_indices.begin(), selected_controller_indices.end(), index);
    if(it != selected_controller_indices.end())
    {
        selected_controller_indices.erase(it);

        if(selected_controller_idx == index)
        {
            selected_controller_idx = selected_controller_indices.empty() ? -1 : selected_controller_indices[0];
        }
    }
}

void LEDViewport3D::ClearSelection()
{
    clearSceneObjectSelection();
    deselectRoomViewport();
}

void LEDViewport3D::SelectEffectVolume(const EffectVolume3D& volume, const GridContext3D& grid)
{
    /* Always end an in-flight drag first — effect_volume_ address is stable, so
       SetTarget alone would not notice a stack-index change mid-gesture. */
    gizmo.CancelDrag();
    clearSceneObjectSelection();
    deselectRoomViewport();
    effect_volume_ = volume;
    effect_volume_grid_ = std::make_unique<GridContext3D>(grid);
    effect_volume_active_ = true;
    gizmo.SetTarget(&effect_volume_);
    gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
    update();
}

void LEDViewport3D::ClearEffectVolumeSelection()
{
    if(!effect_volume_active_)
    {
        return;
    }
    gizmo.CancelDrag();
    effect_volume_active_ = false;
    effect_volume_grid_.reset();
    gizmo.SetTarget(static_cast<EffectVolume3D*>(nullptr));
    update();
}

void LEDViewport3D::SetEffectVolumeGrid(const GridContext3D& grid)
{
    if(!effect_volume_active_)
    {
        return;
    }
    effect_volume_grid_ = std::make_unique<GridContext3D>(grid);
}

bool LEDViewport3D::IsControllerSelected(int index) const
{
    return std::find(selected_controller_indices.begin(), selected_controller_indices.end(), index) != selected_controller_indices.end();
}

void LEDViewport3D::SetReferencePoints(std::vector<std::unique_ptr<VirtualReferencePoint3D>>* ref_points)
{
    reference_points = ref_points;
}

void LEDViewport3D::SetDisplayPlanes(std::vector<std::unique_ptr<DisplayPlane3D>>* planes)
{
    display_planes = planes;
    if(!display_planes)
    {
        selected_display_plane_idx = -1;
    }
    else if(selected_display_plane_idx >= (int)display_planes->size())
    {
        selected_display_plane_idx = -1;
    }

    UpdateGizmoPosition();
    update();
}

void LEDViewport3D::SelectDisplayPlane(int index)
{
    if(display_planes && index >= 0 && index < (int)display_planes->size())
    {
        deselectRoomViewport();
        gizmo.CancelDrag();
        effect_volume_active_ = false;
        effect_volume_grid_.reset();
        selected_controller_indices.clear();
        selected_controller_idx = -1;
        selected_ref_point_idx = -1;
        selected_scene_prop_idx_ = -1;
        selected_display_plane_idx = index;
        gizmo.SetTarget((*display_planes)[index].get());
        gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
        UpdateGizmoPosition();
    }
    else
    {
        selected_display_plane_idx = -1;

        if(selected_controller_idx < 0 && selected_ref_point_idx < 0 && selected_scene_prop_idx_ < 0)
        {
            gizmo.SetTarget(static_cast<DisplayPlane3D*>(nullptr));
        }
    }

    NotifyDisplayPlaneChanged();
    update();
}

void LEDViewport3D::NotifyDisplayPlaneChanged()
{
    if(display_planes && selected_display_plane_idx >= 0 &&
       selected_display_plane_idx < (int)display_planes->size())
    {
        DisplayPlane3D* plane = (*display_planes)[selected_display_plane_idx].get();
        if(plane)
        {
            Transform3D& transform = plane->GetTransform();
            emit DisplayPlanePositionChanged(selected_display_plane_idx,
                                             transform.position.x,
                                             transform.position.y,
                                             transform.position.z);
            emit DisplayPlaneRotationChanged(selected_display_plane_idx,
                                             transform.rotation.x,
                                             transform.rotation.y,
                                             transform.rotation.z);
        }
    }
    else
    {
        emit DisplayPlanePositionChanged(-1, 0.0f, 0.0f, 0.0f);
        emit DisplayPlaneRotationChanged(-1, 0.0f, 0.0f, 0.0f);
    }

    UpdateGizmoPosition();
    update();
}

