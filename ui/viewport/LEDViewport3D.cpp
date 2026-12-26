// SPDX-License-Identifier: GPL-2.0-or-later

#include <QHideEvent>
#include <QShowEvent>
#include <QEvent>
#include <QNativeGestureEvent>
#include <QTimer>
#include <QDateTime>

#include <cmath>
#include <algorithm>

#include "LEDViewport3D.h"
#include "VirtualReferencePoint3D.h"
#include "ScreenCaptureManager.h"
#include "viewport/ViewportLabels.h"
#include "gpu/GpuSupport.h"

LEDViewport3D::LEDViewport3D(QWidget *parent)
    : QRhiWidget(parent)
{
    setApi(GpuSupport::kWidgetApi);
    setSampleCount(4);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    labels_ = new ViewportLabels(this);
    AddQtMismatchNote(this);
    /* Keys and mouse are listed on the view's keys card (ViewportOverlay). */

    gizmo_mode_feedback_timer_.setSingleShot(true);
    connect(&gizmo_mode_feedback_timer_, &QTimer::timeout, this, [this]()
    {
        update();
    });
}

bool LEDViewport3D::ScreenShows(const DisplayPlane3D& screen, bool test_picture) const
{
    return screen_preview_query_ && screen_preview_query_(screen.GetName(), test_picture);
}

bool LEDViewport3D::AnyScreenShowsPreview() const
{
    return display_planes
        && std::any_of(display_planes->begin(), display_planes->end(),
                       [this](const std::unique_ptr<DisplayPlane3D>& plane) { return ScreenShows(*plane, false); });
}

void LEDViewport3D::RefreshScreenPreviews()
{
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
    const bool wanted = viewport_paint_enabled_ && !effect_render_owns_preview_uploads_ && AnyScreenShowsPreview();
    if(wanted == screen_preview_timer_.isActive())
    {
        return;
    }
    if(wanted)
    {
        screen_preview_timer_.start(kScreenPreviewTimerMs, this);
    }
    else
    {
        screen_preview_timer_.stop();
    }
}

void LEDViewport3D::timerEvent(QTimerEvent* event)
{
    if(event->timerId() == screen_preview_timer_.timerId())
    {
        update();
        return;
    }
    QRhiWidget::timerEvent(event);
}

void LEDViewport3D::SetGridScaleMM(float mm_per_unit)
{
    const float next_scale = (mm_per_unit > 0.001f) ? mm_per_unit : 10.0f;
    if(std::fabs(next_scale - grid_scale_mm) > 0.0001f)
    {
        grid_scale_mm = next_scale;
        cached_floor_grid_max_x = -1.0f;   /* grid line spacing in units changed */
        gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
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
        UpdateGizmoPosition();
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
        if((*controller_transforms)[selected_controller_idx]->hidden_by_virtual)
        {
            selected_controller_idx = -1;
        }
    }

    std::vector<int> valid_selected_indices;
    valid_selected_indices.reserve(selected_controller_indices.size());
    for(int idx : selected_controller_indices)
    {
        if(idx >= 0 && idx < controller_count && !(*controller_transforms)[idx]->hidden_by_virtual)
        {
            valid_selected_indices.push_back(idx);
        }
    }
    selected_controller_indices.swap(valid_selected_indices);

    UpdateGizmoPosition();
    update();
}

ControllerTransform* LEDViewport3D::selectedController() const
{
    if(!controller_transforms || selected_controller_idx < 0 || selected_controller_idx >= (int)controller_transforms->size())
    {
        return nullptr;
    }
    ControllerTransform* ctrl = (*controller_transforms)[selected_controller_idx].get();
    return ctrl->hidden_by_virtual ? nullptr : ctrl;
}

VirtualReferencePoint3D* LEDViewport3D::selectedReferencePoint() const
{
    return reference_points && selected_ref_point_idx >= 0 && selected_ref_point_idx < (int)reference_points->size()
               ? (*reference_points)[selected_ref_point_idx].get()
               : nullptr;
}

DisplayPlane3D* LEDViewport3D::selectedDisplayPlane() const
{
    return display_planes && selected_display_plane_idx >= 0 && selected_display_plane_idx < (int)display_planes->size()
               ? (*display_planes)[selected_display_plane_idx].get()
               : nullptr;
}

SceneProp3D* LEDViewport3D::selectedSceneProp() const
{
    return scene_props_ && selected_scene_prop_idx_ >= 0 && selected_scene_prop_idx_ < (int)scene_props_->size()
               ? (*scene_props_)[selected_scene_prop_idx_].get()
               : nullptr;
}

void LEDViewport3D::SelectController(int index)
{
    if(!controller_transforms || index < 0 || index >= (int)controller_transforms->size())
    {
        return;
    }
    ClearSelection();
    if(!(*controller_transforms)[index]->hidden_by_virtual)
    {
        AddControllerToSelection(index);
    }
    UpdateGizmoPosition();
}

SceneObject LEDViewport3D::SelectedObject() const
{
    if(selectedController())
    {
        return {SceneObjectKind::Device, selected_controller_idx};
    }
    if(selectedReferencePoint())
    {
        return {SceneObjectKind::ReferencePoint, selected_ref_point_idx};
    }
    if(selectedDisplayPlane())
    {
        return {SceneObjectKind::DisplayPlane, selected_display_plane_idx};
    }
    if(selectedSceneProp())
    {
        return {SceneObjectKind::SceneProp, selected_scene_prop_idx_};
    }
    return {};
}

void LEDViewport3D::SelectObject(const SceneObject& object)
{
    if(object.kind == SceneObjectKind::Device)
    {
        SelectController(object.index);
        return;
    }
    ClearSelection();
    selected_ref_point_idx     = object.kind == SceneObjectKind::ReferencePoint ? object.index : -1;
    selected_display_plane_idx = object.kind == SceneObjectKind::DisplayPlane ? object.index : -1;
    selected_scene_prop_idx_   = object.kind == SceneObjectKind::SceneProp ? object.index : -1;
    UpdateGizmoPosition();
}

void LEDViewport3D::SetViewportPaintingEnabled(bool enabled)
{
    if(viewport_paint_enabled_ == enabled)
    {
        return;
    }
    viewport_paint_enabled_ = enabled;
    labels_->setVisible(enabled);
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
    RedrawForEffects();
}

void LEDViewport3D::RedrawForEffects()
{
    /* About 30 redraws a second is plenty to watch effects by. Each redraw shares the window
       thread with the effect loop (and waits on a GPU a game keeps busy), so drawing at the
       full effect rate took time away from the LEDs. */
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 since = now - colors_redraw_last_ms_;
    if(since >= kColorsRedrawGapMs || since < 0)
    {
        colors_redraw_last_ms_ = now;
        QRhiWidget::update(); /* the labels don't move with the colours */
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
        QRhiWidget::update(); /* the labels don't move with the colours */
    });
}

bool LEDViewport3D::canFrameSelection() const
{
    return gizmo.IsActive() || room_viewport_selected_;
}

bool LEDViewport3D::FocusSelectionInView()
{
    if(!canFrameSelection())
    {
        return false;
    }
    if(!gizmo.IsActive())
    {
        const Vector3D extents = GetRoomExtents();
        lookAt({extents.x * 0.5f, extents.y * 0.5f, extents.z * 0.5f},
               std::max({extents.x, extents.y, extents.z}) * 1.1f);
        return true;
    }
    /* A device with more around it: it is the lights near it that say where it is. */
    const Vector3D half = selectedHalfSize();
    const float size = 2.0f * std::max({half.x, half.y, half.z});
    lookAt(gizmo.GetPosition(), size > 0.0f ? size * (selectedController() ? 2.2f : 1.25f)
                                            : MMToGridUnits(600.0f, grid_scale_mm));
    return true;
}

void LEDViewport3D::SetRotateSnapEnabled(bool enabled)
{
    rotate_snap_enabled_ = enabled;
    gizmo.SetRotateSnapEnabled(enabled);
}

void LEDViewport3D::SetGridSnapEnabled(bool enabled)
{
    if(grid_snap_enabled == enabled)
    {
        return;
    }
    grid_snap_enabled = enabled;
    gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
    update();
    emit GridSnapChanged(enabled);
}

void LEDViewport3D::SetRoomDimensions(float width, float depth, float height, bool room)
{
    room_width = width;
    room_depth = depth;
    room_height = height;
    has_room_walls_ = room;
    cached_floor_grid_max_x = -1.0f;
    update();
}

void LEDViewport3D::UpdateGizmoPosition()
{
    if(effect_volume_active_)
    {
        gizmo.SetTarget(&effect_volume_);
    }
    else if(SceneProp3D* prop = selectedSceneProp())
    {
        gizmo.SetTarget(&prop->GetTransform());
    }
    else if(DisplayPlane3D* plane = selectedDisplayPlane())
    {
        gizmo.SetTarget(&plane->GetTransform());
    }
    else if(VirtualReferencePoint3D* point = selectedReferencePoint())
    {
        gizmo.SetTarget(&point->GetTransform());
    }
    else if(ControllerTransform* ctrl = selectedController())
    {
        gizmo.SetTarget(&ctrl->transform);
    }
    else
    {
        gizmo.ClearTarget();
    }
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
    }
    else
    {
        emit SceneObjectMoved();
    }
}

void LEDViewport3D::initialize(QRhiCommandBuffer* /*commands*/)
{
    /* Runs for every new size too. The device is new at the start and when the view moves to another
       window. */
    if(GpuSupport::QtMatches() && renderer_.Initialize(rhi(), renderTarget()))
    {
        overlay_layers_.clear(); /* layers not uploaded yet are plain pixels: kept */
        emit ViewportPaintingResumed();
    }
}

void LEDViewport3D::releaseResources()
{
    renderer_.Release();
}

void LEDViewport3D::hideEvent(QHideEvent* event)
{
    QRhiWidget::hideEvent(event);
    viewport_paint_enabled_ = false;
    SyncScreenPreviewTimer(); /* the 50 ms preview timer kept waking while hidden */
}

void LEDViewport3D::showEvent(QShowEvent* event)
{
    QRhiWidget::showEvent(event);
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
    refreshLabels();
    QRhiWidget::update();
}

void LEDViewport3D::resizeEvent(QResizeEvent* event)
{
    QRhiWidget::resizeEvent(event);
    syncViewSize();
}

void LEDViewport3D::syncViewSize()
{
    gizmo.SetDevicePixelRatio(devicePixelRatioF());
    refreshLabels();
}

bool LEDViewport3D::event(QEvent* event)
{
    /* Trackpad pinch (macOS; some Linux touchpads): zoom like the wheel. */
    if(event->type() == QEvent::NativeGesture)
    {
        const QNativeGestureEvent* gesture = static_cast<QNativeGestureEvent*>(event);
        if(gesture->gestureType() == Qt::ZoomNativeGesture)
        {
            zoomBy(std::clamp(1.0f - (float)gesture->value(), 0.5f, 2.0f));
            return true;
        }
    }
    if(event->type() == QEvent::DevicePixelRatioChange)
    {
        syncViewSize();
        update();
    }
    return QRhiWidget::event(event);
}

Vector3D LEDViewport3D::GetRoomExtents() const
{
    return {MMToGridUnits(room_width, grid_scale_mm), MMToGridUnits(room_height, grid_scale_mm),
            MMToGridUnits(room_depth, grid_scale_mm)};
}

void LEDViewport3D::AddControllerToSelection(int index)
{
    if(index < 0 || !controller_transforms || index >= (int)controller_transforms->size())
    {
        return;
    }

    if(IsControllerSelected(index))
    {
        return;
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
    update();
}

void LEDViewport3D::SelectEffectVolume(const EffectVolume3D& volume, const GridContext3D& grid)
{
    ClearSelection(); /* ends a drag of another layer's volume too: it is the same object */
    effect_volume_ = volume;
    effect_volume_grid_ = std::make_unique<GridContext3D>(grid);
    effect_volume_active_ = true;
    UpdateGizmoPosition();
}

void LEDViewport3D::ClearEffectVolumeSelection()
{
    if(!effect_volume_active_)
    {
        return;
    }
    effect_volume_active_ = false;
    effect_volume_grid_.reset();
    gizmo.CancelDrag();
    UpdateGizmoPosition();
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
    UpdateGizmoPosition();
    update();
}

void LEDViewport3D::SetDisplayPlanes(std::vector<std::unique_ptr<DisplayPlane3D>>* planes)
{
    display_planes = planes;
    if(!selectedDisplayPlane())
    {
        selected_display_plane_idx = -1;
    }
    UpdateGizmoPosition();
    update();
}

