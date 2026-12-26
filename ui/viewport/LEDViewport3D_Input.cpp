// SPDX-License-Identifier: GPL-2.0-or-later

#include <QActionGroup>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QShortcut>
#include <QWheelEvent>

#include <algorithm>
#include <cfloat>
#include <cmath>

#include "LEDViewport3D.h"
#include "ControllerDisplayUtils.h"
#include "ControllerLayout3D.h"
#include "Geometry3DUtils.h"
#include "VirtualReferencePoint3D.h"

static constexpr float kRoomTurntableDegreesPerPx = 0.25f;
static constexpr float kOrbitDegreesPerPx = 0.3f;
static constexpr float kClickSlopPx = 3.0f;

/* Window coords for picking: pixels, origin bottom-left. */
static QPoint WindowPos(const QMouseEvent* event, const QWidget* widget, const ViewportFrame& frame)
{
    const double scale_x = (double)frame.viewport[2] / (double)std::max(1, widget->width());
    const double scale_y = (double)frame.viewport[3] / (double)std::max(1, widget->height());
    return QPoint((int)std::lround(event->position().x() * scale_x),
                  frame.viewport[3] - (int)std::lround(event->position().y() * scale_y));
}

void LEDViewport3D::mousePressEvent(QMouseEvent* event)
{
    setFocus(Qt::MouseFocusReason);
    last_mouse_pos = event->position().toPoint();
    click_start_pos = last_mouse_pos;

    if(event->button() == Qt::LeftButton)
    {
        pressLeft(event);
    }
    else if(event->button() == Qt::MiddleButton)
    {
        clearCameraDragState();
        dragging_pan = true;
    }
    else if(event->button() == Qt::RightButton)
    {
        /* Shift + right drag pans too: trackpads (every MacBook) have no middle button. */
        clearCameraDragState();
        dragging_pan = (event->modifiers() & Qt::ShiftModifier) != 0;
        dragging_rotate = !dragging_pan;
    }
}

void LEDViewport3D::pressLeft(QMouseEvent* event)
{
    clearCameraDragState();
    const ViewportFrame frame = BuildViewportFrame();
    const QPoint at = WindowPos(event, this, frame);

    const bool had_object_selected = gizmo.IsActive();
    syncGizmoSize();
    if(gizmo.HandleMousePress(event, at.x(), at.y(), frame))
    {
        update();
        return;
    }

    Ray3D ray;
    if(!ViewportRay::ThroughWindow(frame, at.x(), at.y(), ray))
    {
        return;
    }
    if(pickObject(ray, (event->modifiers() & Qt::ControlModifier) != 0))
    {
        update();
        return;
    }

    /* Nothing under the mouse. Dragging spins a selected room and slides the view otherwise; a click is
       settled on release. */
    if(pickRoomVolume(ray) && !had_object_selected)
    {
        selectRoomViewport();
        dragging_room_turntable = true;
        return;
    }
    dragging_grab = true;
}

bool LEDViewport3D::pickObject(const Ray3D& ray, bool add_to_selection)
{
    const int controller = PickController(ray);
    if(controller >= 0)
    {
        if(!add_to_selection)
        {
            SelectController(controller);
        }
        else if(IsControllerSelected(controller))
        {
            RemoveControllerFromSelection(controller);
        }
        else
        {
            /* Only devices are selected together. */
            if(selected_controller_indices.empty())
            {
                ClearSelection();
            }
            AddControllerToSelection(controller);
        }
        UpdateGizmoPosition();
        emit SceneObjectSelected();
        return true;
    }

    const int reference_point = PickReferencePoint(ray);
    if(reference_point >= 0)
    {
        SelectObject({SceneObjectKind::ReferencePoint, reference_point});
        emit SceneObjectSelected();
        return true;
    }

    const int plane = PickDisplayPlane(ray);
    if(plane >= 0)
    {
        SelectObject({SceneObjectKind::DisplayPlane, plane});
        emit SceneObjectSelected();
        return true;
    }

    const int prop = PickSceneProp(ray);
    if(prop >= 0)
    {
        SelectObject({SceneObjectKind::SceneProp, prop});
        emit SceneObjectSelected();
        return true;
    }
    return false;
}

void LEDViewport3D::mouseMoveEvent(QMouseEvent* event)
{
    const QPoint pos = event->position().toPoint();
    const float delta_x = (float)(pos.x() - last_mouse_pos.x());
    const float delta_y = (float)(pos.y() - last_mouse_pos.y());
    last_mouse_pos = pos;

    const ViewportFrame frame = BuildViewportFrame();
    if(gizmo.IsActive())
    {
        const GizmoAxis hovered = gizmo.GetHoverAxis();
        const QPoint at = WindowPos(event, this, frame);
        syncGizmoSize();
        if(gizmo.HandleMouseMove(event, at.x(), at.y(), frame))
        {
            if(gizmo.IsDragging())
            {
                gizmoMoved();
            }
            update();
            return;
        }
        if(gizmo.GetHoverAxis() != hovered)
        {
            update();
        }
    }

    const Qt::MouseButtons held = event->buttons();
    if(dragging_room_turntable && (held & Qt::LeftButton))
    {
        room_turntable_yaw_deg += delta_x * kRoomTurntableDegreesPerPx;
        room_turntable_pitch_deg = std::clamp(room_turntable_pitch_deg + delta_y * kRoomTurntableDegreesPerPx,
                                              -kMostPitchDegrees, kMostPitchDegrees);
    }
    else if(dragging_grab && (held & Qt::LeftButton))
    {
        /* Slide over the floor. */
        const float by = 0.003f * camera_distance;
        const float yaw = camera_yaw * 3.14159265f / 180.0f;
        camera_target_x += (std::sin(yaw) * delta_x + std::cos(yaw) * delta_y) * by;
        camera_target_z += (-std::cos(yaw) * delta_x + std::sin(yaw) * delta_y) * by;
    }
    else if(dragging_rotate && (held & Qt::RightButton))
    {
        camera_yaw += delta_x * kOrbitDegreesPerPx;
        camera_pitch = std::clamp(camera_pitch + delta_y * kOrbitDegreesPerPx, -kMostPitchDegrees, kMostPitchDegrees);
    }
    else if(dragging_pan && (held & (Qt::MiddleButton | Qt::RightButton)))
    {
        /* Along the view's own right (row 0) and up (row 1). */
        const float by = 0.002f * camera_distance;
        const float* m = frame.view.m;
        camera_target_x += (m[1] * delta_y - m[0] * delta_x) * by;
        camera_target_y += (m[5] * delta_y - m[4] * delta_x) * by;
        camera_target_z += (m[9] * delta_y - m[8] * delta_x) * by;
    }
    else
    {
        clearCameraDragState();
        return;
    }
    update();
}

void LEDViewport3D::gizmoMoved()
{
    if(effect_volume_active_)
    {
        emit EffectVolumeChanged(effect_volume_.stack_index); /* the lights follow the drag */
        return;
    }
    if(ControllerTransform* ctrl = selectedController())
    {
        ControllerLayout3D::UpdateWorldPositions(ctrl);
    }
    emit GizmoDragMoved();
}

void LEDViewport3D::mouseReleaseEvent(QMouseEvent* event)
{
    const QPoint moved = event->position().toPoint() - click_start_pos;
    const bool click = std::hypot((float)moved.x(), (float)moved.y()) < kClickSlopPx;

    if(event->button() == Qt::LeftButton)
    {
        const bool gizmo_was_dragging = gizmo.IsDragging();
        const GizmoMode mode = gizmo.GetMode();
        gizmo.HandleMouseRelease();
        if(gizmo.GetMode() != mode)
        {
            showGizmoModeFeedback();
        }
        if(gizmo_was_dragging)
        {
            emitGizmoDragCompleted();
        }
        else if(dragging_grab && click)
        {
            Ray3D ray;
            const ViewportFrame frame = BuildViewportFrame();
            const QPoint at = WindowPos(event, this, frame);
            if(ViewportRay::ThroughWindow(frame, at.x(), at.y(), ray) && pickRoomVolume(ray))
            {
                selectRoomViewport();
            }
            else
            {
                selectNothing();
            }
        }
    }
    clearCameraDragState();
    if(event->button() == Qt::RightButton && click && canFrameSelection())
    {
        showSelectionContextMenu(event->globalPosition().toPoint());
    }
    update();
}

void LEDViewport3D::leaveEvent(QEvent* event)
{
    QRhiWidget::leaveEvent(event);
    clearCameraDragState();
}

void LEDViewport3D::wheelEvent(QWheelEvent* event)
{
    const int pixels = event->pixelDelta().y();
    const float steps = (float)(pixels != 0 ? pixels : event->angleDelta().y()) / 120.0f;
    zoomBy(std::clamp(1.0f - steps * 0.1f, 0.5f, 2.0f));
}

void LEDViewport3D::showSelectionContextMenu(const QPoint& global_pos)
{
    QMenu menu(this);
    QAction* frame = menu.addAction(tr("Frame selection") + QStringLiteral("\tF"));
    connect(frame, &QAction::triggered, this, &LEDViewport3D::FocusSelectionInView);
    if(selectedController())
    {
        QAction* remove = menu.addAction(tr("Remove from the 3D view...") + QStringLiteral("\tDel"));
        connect(remove, &QAction::triggered, this, &LEDViewport3D::askToRemoveSelectedController);
    }

    if(gizmo.IsActive())
    {
        menu.addSeparator();
        QActionGroup* tools = new QActionGroup(&menu);
        static const char* const keys[] = {"\tW", "\tE", "\tR", "\tY", "\tT"};
        for(int mode = GIZMO_MODE_MOVE; mode <= GIZMO_MODE_FREEROAM; ++mode)
        {
            QAction* tool = tools->addAction(GizmoModeName(mode) + QLatin1String(keys[mode]));
            tool->setCheckable(true);
            tool->setChecked(mode == GizmoModeValue());
            connect(tool, &QAction::triggered, this, [this, mode]() { SetGizmoMode(mode); });
        }
        menu.addActions(tools->actions());

        menu.addSeparator();
        QAction* snap = menu.addAction(tr("Snap moves to the grid") + QStringLiteral("\tQ"));
        snap->setCheckable(true);
        snap->setChecked(grid_snap_enabled);
        connect(snap, &QAction::triggered, this, &LEDViewport3D::SetGridSnapEnabled);
    }
    menu.exec(global_pos);
}

void LEDViewport3D::askToRemoveSelectedController()
{
    const ControllerTransform* ctrl = selectedController();
    if(!ctrl)
    {
        return;
    }
    const QString name = ControllerDisplay::PlacedDeviceName(*ctrl);
    if(QMessageBox::question(this, tr("Remove from the 3D view"), tr("Remove '%1' from the 3D view?").arg(name),
                             QMessageBox::Yes | QMessageBox::No)
       == QMessageBox::Yes)
    {
        emit ControllerDeleteRequested(selected_controller_idx);
    }
}

void LEDViewport3D::installViewportKeyboardShortcuts(QWidget* scope)
{
    auto add_key = [&](Qt::Key key, auto action)
    {
        QShortcut* shortcut = new QShortcut(QKeySequence(key), scope);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        shortcut->setAutoRepeat(false);
        connect(shortcut, &QShortcut::activated, this, action);
    };
    add_key(Qt::Key_W, [this]() { SetGizmoMode(GIZMO_MODE_MOVE); });
    add_key(Qt::Key_E, [this]() { SetGizmoMode(GIZMO_MODE_ROTATE); });
    add_key(Qt::Key_R, [this]() { SetGizmoMode(GIZMO_MODE_SCALE); });
    add_key(Qt::Key_Y, [this]() { SetGizmoMode(GIZMO_MODE_SKEW); });
    add_key(Qt::Key_T, [this]() { SetGizmoMode(GIZMO_MODE_FREEROAM); });
    add_key(Qt::Key_Q, [this]() { SetGridSnapEnabled(!grid_snap_enabled); });
    add_key(Qt::Key_Delete, [this]() { askToRemoveSelectedController(); });
    add_key(Qt::Key_Backspace, [this]() { askToRemoveSelectedController(); });
    add_key(Qt::Key_F, [this]() { FocusSelectionInView(); });
    add_key(Qt::Key_Home, [this]() { ResetCameraToDefault(); });
}

void LEDViewport3D::keyPressEvent(QKeyEvent* event)
{
    /* Only while the view has the focus; the other keys are shortcuts of the whole page. */
    if(event->key() == Qt::Key_Escape)
    {
        selectNothing();
        event->accept();
        return;
    }
    QRhiWidget::keyPressEvent(event);
}

/* The ray as an object that was moved, turned and sized sees it. Distances along it stay the room's. */
static Ray3D RayInside(const Ray3D& ray, const Transform3D& transform,
                       Vector3D (*to_local)(const Vector3D&, const Transform3D&))
{
    const Vector3D origin = to_local(ray.origin, transform);
    return {origin, ViewportRay::Subtract(to_local(ViewportRay::PointAt(ray, 1.0f), transform), origin)};
}

int LEDViewport3D::PickController(const Ray3D& ray) const
{
    float closest = FLT_MAX;
    int picked = -1;
    for(size_t i = 0; controller_transforms && i < controller_transforms->size(); i++)
    {
        const ControllerTransform* ctrl = (*controller_transforms)[i].get();
        if(ctrl->hidden_by_virtual || ctrl->IsWaiting())
        {
            continue;
        }
        const Bounds3D box = ControllerBounds(ctrl);
        const Vector3D middle = ControllerLayout3D::GetLedLocalCenter(ctrl);
        float distance = 0.0f;
        if(ViewportRay::HitsBox(RayInside(ray, ctrl->transform, Geometry3D::TransformWorldToLocalScaled),
                                ViewportRay::Subtract(box.lo, middle), ViewportRay::Subtract(box.hi, middle), distance)
           && distance < closest)
        {
            closest = distance;
            picked = (int)i;
        }
    }
    return picked;
}

int LEDViewport3D::PickReferencePoint(const Ray3D& ray) const
{
    float closest = FLT_MAX;
    int picked = -1;
    for(size_t i = 0; reference_points && i < reference_points->size(); i++)
    {
        const VirtualReferencePoint3D* point = (*reference_points)[i].get();
        /* The markers are small: a near miss counts too. */
        const float reach = std::max(ReferencePointRadius(point), ViewHeightAt(point->GetPosition()) * 0.01f);
        float distance = 0.0f;
        if(point->IsVisible()
           && ViewportRay::HitsSphere(ray, point->GetPosition(), reach, distance)
           && distance < closest)
        {
            closest = distance;
            picked = (int)i;
        }
    }
    return picked;
}

int LEDViewport3D::PickDisplayPlane(const Ray3D& ray) const
{
    float closest = FLT_MAX;
    int picked = -1;
    for(size_t i = 0; display_planes && i < display_planes->size(); i++)
    {
        const DisplayPlane3D* plane = (*display_planes)[i].get();
        if(!plane->IsVisible())
        {
            continue;
        }
        const Ray3D local = RayInside(ray, plane->GetTransform(), Geometry3D::TransformDisplayPlaneWorldToLocal);
        if(std::fabs(local.direction.z) < 1e-6f)
        {
            continue;
        }
        /* A little past the edges counts too. */
        const float distance = -local.origin.z / local.direction.z;
        const Vector3D hit = ViewportRay::PointAt(local, distance);
        if(distance > 0.0f && distance < closest
           && std::fabs(hit.x) <= MMToGridUnits(plane->GetWidthMM(), grid_scale_mm) * 0.54f
           && std::fabs(hit.y) <= MMToGridUnits(plane->GetHeightMM(), grid_scale_mm) * 0.54f)
        {
            closest = distance;
            picked = (int)i;
        }
    }
    return picked;
}

int LEDViewport3D::PickSceneProp(const Ray3D& ray) const
{
    float closest = FLT_MAX;
    int picked = -1;
    for(size_t i = 0; scene_props_ && i < scene_props_->size(); ++i)
    {
        const SceneProp3D* prop = (*scene_props_)[i].get();
        if(!prop->IsVisible())
        {
            continue;
        }
        const Vector3D half = {MMToGridUnits(prop->GetWidthMM(), grid_scale_mm) * 0.5f,
                               MMToGridUnits(prop->GetHeightMM(), grid_scale_mm) * 0.5f,
                               MMToGridUnits(prop->GetDepthMM(), grid_scale_mm) * 0.5f};
        float distance = 0.0f;
        if(ViewportRay::HitsBox(RayInside(ray, prop->GetTransform(), Geometry3D::TransformWorldToLocalScaled),
                                ViewportRay::Times(half, -1.0f), half, distance)
           && distance < closest)
        {
            closest = distance;
            picked = (int)i;
        }
    }
    return picked;
}
