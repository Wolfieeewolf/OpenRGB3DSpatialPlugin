// SPDX-License-Identifier: GPL-2.0-or-later

#include <QMouseEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QFocusEvent>
#include <QEvent>
#include <QShortcut>
#include <QMessageBox>
#include <QMenu>

#include <cmath>
#include <cfloat>
#include <cstring>
#include <algorithm>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "QtCompat.h"
#include "LEDViewport3D.h"
#include "LEDViewport3D_Internal.h"
#include "ControllerDisplayUtils.h"
#include "ControllerLayout3D.h"
#include "Geometry3DUtils.h"
#include "viewport/ViewportMath.h"
#include "viewport/ViewportGLFormat.h"
#include "VirtualReferencePoint3D.h"

#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif

static constexpr float kRoomTurntableSpinSensitivity = 0.25f;
static constexpr float kViewportClickSlopQtPx = 3.0f;

static void MapQtMouseToGlWindow(const QWidget* widget, const QMouseEvent* event, const GLint vp[4], int& out_win_x, int& out_win_y)
{
    const int qw = std::max(1, widget->width());
    const int qh = std::max(1, widget->height());
    const int vp_w = std::max(1, (int)vp[2]);
    const int vp_h = std::max(1, (int)vp[3]);
    const double scale_x = (double)vp_w / (double)qw;
    const double scale_y = (double)vp_h / (double)qh;
    out_win_x = vp[0] + (int)std::lround((double)MOUSE_EVENT_X(event) * scale_x);
    const int y_from_top = (int)std::lround((double)MOUSE_EVENT_Y(event) * scale_y);
    out_win_y = vp[1] + vp_h - y_from_top;
}



void LEDViewport3D::mousePressEvent(QMouseEvent *event)
{
    setFocus(Qt::MouseFocusReason);
    last_mouse_pos = QPoint((int)MOUSE_EVENT_X(event), (int)MOUSE_EVENT_Y(event));
    click_start_pos = QPoint((int)MOUSE_EVENT_X(event), (int)MOUSE_EVENT_Y(event));

    float modelview[16];
    float projection[16];
    int viewport[4];
    loadScenePickMatrices(modelview, projection, viewport);

    int gl_win_x = 0;
    int gl_win_y = 0;
    MapQtMouseToGlWindow(this, event, reinterpret_cast<const GLint*>(viewport), gl_win_x, gl_win_y);

    if(event->button() == Qt::LeftButton)
    {
        bool has_controller_selected = (selected_controller_idx >= 0 && controller_transforms &&
                                        selected_controller_idx < (int)controller_transforms->size());
        bool has_ref_point_selected = (selected_ref_point_idx >= 0 && reference_points &&
                                       selected_ref_point_idx < (int)reference_points->size());
        bool has_display_plane_selected = (selected_display_plane_idx >= 0 && display_planes &&
                                           selected_display_plane_idx < (int)display_planes->size());
        bool has_scene_prop_selected = (selected_scene_prop_idx_ >= 0 && scene_props_ &&
                                        selected_scene_prop_idx_ < (int)scene_props_->size());

        if(has_controller_selected || has_ref_point_selected || has_display_plane_selected
           || has_scene_prop_selected || effect_volume_active_)
        {
            if(effect_volume_active_)
            {
                gizmo.SetTarget(&effect_volume_);
            }
            gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
            syncGizmoScreenScale();
            if(gizmo.HandleMousePress(event, gl_win_x, gl_win_y, modelview, projection, viewport))
            {
                update();
                return;
            }
        }

        Ray3D ray{};
        if(!buildPickRay(gl_win_x, gl_win_y, ray))
        {
            clearCameraDragState();
            dragging_grab = true;
            return;
        }

        const int picked_controller = PickController(ray);
        if(picked_controller >= 0)
        {
            if(event->modifiers() & Qt::ControlModifier)
            {
                deselectRoomViewport();
                selected_ref_point_idx = -1;
                selected_display_plane_idx = -1;
                if(IsControllerSelected(picked_controller))
                {
                    RemoveControllerFromSelection(picked_controller);
                    if(selected_controller_idx >= 0 && controller_transforms &&
                       selected_controller_idx < (int)controller_transforms->size())
                    {
                        ControllerTransform* ctrl = (*controller_transforms)[selected_controller_idx].get();
                        gizmo.SetTarget(ctrl);
                        gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
                        UpdateGizmoPosition();
                    }
                    else
                    {
                        gizmo.SetTarget(static_cast<DisplayPlane3D*>(nullptr));
                    }
                }
                else
                {
                    AddControllerToSelection(picked_controller);
                    if(controller_transforms && picked_controller < (int)controller_transforms->size())
                    {
                        ControllerTransform* ctrl = (*controller_transforms)[picked_controller].get();
                        gizmo.SetTarget(ctrl);
                        gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
                        UpdateGizmoPosition();
                    }
                }
                emit ControllerSelected(selected_controller_idx);
                update();
                return;
            }

            ClearSelection();
            AddControllerToSelection(picked_controller);
            SelectController(picked_controller);
            emit ControllerSelected(picked_controller);
            update();
            return;
        }

        const int picked_ref_point = PickReferencePoint(ray);
        if(picked_ref_point >= 0)
        {
            ClearSelection();
            SelectReferencePoint(picked_ref_point);
            emit ReferencePointSelected(picked_ref_point);
            update();
            return;
        }

        // Display planes must be picked on press (same as controllers). Otherwise a miss on the
        // thin gizmo falls through to the room AABB, clears the plane, and starts turntable spin.
        const int picked_plane = PickDisplayPlane(ray);
        if(picked_plane >= 0)
        {
            ClearSelection();
            SelectDisplayPlane(picked_plane);
            emit DisplayPlaneSelected(picked_plane);
            update();
            return;
        }

        const int picked_prop = PickSceneProp(ray);
        if(picked_prop >= 0)
        {
            ClearSelection();
            SelectSceneProp(picked_prop);
            emit ScenePropSelected(picked_prop);
            update();
            return;
        }

        dragging_grab = false;
        dragging_pan = false;
        dragging_rotate = false;
        if(room_viewport_selected_)
        {
            // Only spin when the click is on the room volume; otherwise treat as grab so
            // release can still click-pick controllers/planes consistently.
            if(pickRoomVolume(ray))
            {
                dragging_room_turntable = true;
            }
            else
            {
                dragging_grab = true;
            }
            return;
        }
        const bool had_object_selection = has_controller_selected || has_ref_point_selected
            || has_display_plane_selected || has_scene_prop_selected || effect_volume_active_;
        if(pickRoomVolume(ray))
        {
            if(had_object_selection)
            {
                dragging_grab = true;
                return;
            }
            selectRoomViewport();
            dragging_room_turntable = true;
            return;
        }

        dragging_grab = true;
        return;
    }
    else if(event->button() == Qt::MiddleButton)
    {
        dragging_grab = false;
        dragging_pan = true;
        dragging_rotate = false;
    }
    else if(event->button() == Qt::RightButton)
    {
        /* Shift + right drag pans too: trackpads (every MacBook) have no middle button. */
        const bool pan = (event->modifiers() & Qt::ShiftModifier) != 0;
        dragging_grab = false;
        dragging_pan = pan;
        dragging_rotate = !pan;
    }
}

void LEDViewport3D::mouseMoveEvent(QMouseEvent *event)
{
    QPoint current_pos((int)MOUSE_EVENT_X(event), (int)MOUSE_EVENT_Y(event));
    QPoint delta = current_pos - last_mouse_pos;

    float modelview[16];
    float projection[16];
    int viewport[4];
    // Camera view for pan axes; scene (V*T) for gizmo hover/drag.
    loadPickMatrices(modelview, projection, viewport);

    const float delta_x = (float)delta.x();
    const float delta_y = (float)delta.y();

    int gl_win_x = 0;
    int gl_win_y = 0;
    MapQtMouseToGlWindow(this, event, reinterpret_cast<const GLint*>(viewport), gl_win_x, gl_win_y);

    gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
    syncGizmoScreenScale();

    const bool left_held = (event->buttons() & Qt::LeftButton) != 0;
    float gizmo_modelview[16];
    float gizmo_projection[16];
    int gizmo_viewport[4];
    loadScenePickMatrices(gizmo_modelview, gizmo_projection, gizmo_viewport);
    if(gizmo.IsActive() && gizmo.HandleMouseMove(event, gl_win_x, gl_win_y, gizmo_modelview, gizmo_projection, gizmo_viewport))
    {
        if(gizmo.IsDragging())
        {
            if(selected_controller_idx >= 0 && controller_transforms &&
               selected_controller_idx < (int)controller_transforms->size())
            {
                ControllerTransform* ctrl = (*controller_transforms)[selected_controller_idx].get();
                if(ctrl)
                {
                    ControllerLayout3D::MarkWorldPositionsDirty(ctrl);
                    ControllerLayout3D::UpdateWorldPositions(ctrl);
                }
            }
            else if(effect_volume_active_)
            {
                /* Live write-back so LEDs and the wireframe track the drag. */
                emit EffectVolumeChanged(effect_volume_.stack_index);
            }
            if(!effect_volume_active_)
            {
                emit GizmoDragMoved();
            }
        }

        last_gizmo_hover_axis = gizmo.GetHoverAxis();
        update();
        last_mouse_pos = current_pos;
        return;
    }

    if(gizmo.IsActive())
    {
        const GizmoAxis hover = gizmo.GetHoverAxis();
        if(hover != last_gizmo_hover_axis)
        {
            last_gizmo_hover_axis = hover;
            update();
            last_mouse_pos = current_pos;
            return;
        }
    }

    if(dragging_room_turntable && left_held)
    {
        room_turntable_yaw_deg += delta_x * kRoomTurntableSpinSensitivity;
        room_turntable_pitch_deg += delta_y * kRoomTurntableSpinSensitivity;
        clampRoomTurntablePitch();
        pick_matrices_valid_ = false;
        update();
    }
    else if(dragging_grab && left_held)
    {
        float grab_sensitivity = 0.003f * camera_distance;

        float yaw_rad = camera_yaw * M_PI / 180.0f;

        float right_x = -sinf(yaw_rad);
        float right_z = cosf(yaw_rad);

        float forward_x = cosf(yaw_rad);
        float forward_z = sinf(yaw_rad);

        camera_target_x -= right_x * delta_x * grab_sensitivity;
        camera_target_z -= right_z * delta_x * grab_sensitivity;

        camera_target_x += forward_x * delta_y * grab_sensitivity;
        camera_target_z += forward_z * delta_y * grab_sensitivity;

        pick_matrices_valid_ = false;
        update();
    }
    else if(dragging_rotate && (event->buttons() & Qt::RightButton))
    {
        float orbit_sensitivity = 0.3f;
        camera_yaw += delta_x * orbit_sensitivity;
        camera_pitch += delta_y * orbit_sensitivity;

        if(camera_pitch > 89.0f)
        {
            camera_pitch = 89.0f;
        }
        if(camera_pitch < -89.0f)
        {
            camera_pitch = -89.0f;
        }

        pick_matrices_valid_ = false;
        update();
    }
    else if(dragging_pan && (event->buttons() & (Qt::MiddleButton | Qt::RightButton)))
    {
        float pan_sensitivity = 0.002f * camera_distance;

        /* View-space axes from camera LookAt (row 0 = right, row 1 = up).
         * Horizontal matches left-drag grab: mouse right → content follows (target − right). */
        const float right_x = modelview[0];
        const float right_y = modelview[4];
        const float right_z = modelview[8];
        const float up_x = modelview[1];
        const float up_y = modelview[5];
        const float up_z = modelview[9];

        camera_target_x -= right_x * delta_x * pan_sensitivity;
        camera_target_y -= right_y * delta_x * pan_sensitivity;
        camera_target_z -= right_z * delta_x * pan_sensitivity;
        camera_target_x += up_x * delta_y * pan_sensitivity;
        camera_target_y += up_y * delta_y * pan_sensitivity;
        camera_target_z += up_z * delta_y * pan_sensitivity;

        pick_matrices_valid_ = false;
        update();
    }
    else
    {
        clearCameraDragState();
    }

    last_mouse_pos = current_pos;
}

void LEDViewport3D::mouseReleaseEvent(QMouseEvent *event)
{
    int viewport[4];
    loadPickViewport(viewport);
    int gl_win_x = 0;
    int gl_win_y = 0;
    MapQtMouseToGlWindow(this, event, reinterpret_cast<const GLint*>(viewport), gl_win_x, gl_win_y);

    if(dragging_grab && event->button() == Qt::LeftButton)
    {
        const QPoint delta = MOUSE_EVENT_POS(event) - click_start_pos;
        const float distance = sqrtf((float)(delta.x() * delta.x() + delta.y() * delta.y()));

        if(distance < kViewportClickSlopQtPx)
        {
            applyViewportClickPick(gl_win_x, gl_win_y);
        }
    }
    // Middle button is pan-only (no click-pick); left click owns selection.

    const bool gizmo_was_dragging = gizmo.IsDragging();
    const GizmoMode gizmo_mode_before_release = gizmo.GetMode();
    gizmo.HandleMouseRelease(event);
    if(gizmo.GetMode() != gizmo_mode_before_release)
    {
        showGizmoModeFeedback();
    }
    if(gizmo_was_dragging)
    {
        emitGizmoDragCompleted();
    }
    if(dragging_room_turntable && event->button() == Qt::LeftButton)
    {
        const QPoint delta = MOUSE_EVENT_POS(event) - click_start_pos;
        const float distance = sqrtf((float)(delta.x() * delta.x() + delta.y() * delta.y()));
        if(distance < kViewportClickSlopQtPx)
        {
            // Click (not drag): full pick so controllers inside the spun room still win.
            applyViewportClickPick(gl_win_x, gl_win_y);
        }
    }
    if(event->button() == Qt::LeftButton)
    {
        dragging_grab = false;
        dragging_room_turntable = false;
    }
    else if(event->button() == Qt::MiddleButton)
    {
        dragging_pan = false;
    }
    else if(event->button() == Qt::RightButton)
    {
        dragging_rotate = false;
        dragging_pan = false;
        const QPoint delta = MOUSE_EVENT_POS(event) - click_start_pos;
        const float distance = sqrtf((float)(delta.x() * delta.x() + delta.y() * delta.y()));
        if(distance < kViewportClickSlopQtPx && hasViewportSelectionForContextMenu())
        {
            showSelectionContextMenu(event->globalPosition().toPoint());
        }
    }
    update();
}

void LEDViewport3D::leaveEvent(QEvent *event)
{
    QOpenGLWidget::leaveEvent(event);
    clearCameraDragState();
}

void LEDViewport3D::wheelEvent(QWheelEvent *event)
{
    float delta = 0.0f;
    const QPoint pixel_delta = event->pixelDelta();
    if(pixel_delta.y() != 0)
    {
        delta = (float)pixel_delta.y() / 120.0f;
    }
    else
    {
        delta = event->angleDelta().y() / 120.0f;
    }

    float zoom_factor = 1.0f - (delta * 0.1f);

    camera_distance *= zoom_factor;

    if(camera_distance < 1.0f)
    {
        camera_distance = 1.0f;
    }
    if(camera_distance > 50000.0f)
    {
        camera_distance = 50000.0f;
    }

    pick_matrices_valid_ = false;
    update();
}

void LEDViewport3D::applyGizmoMoveMode()
{
    gizmo.SetMode(GIZMO_MODE_MOVE);
    showGizmoModeFeedback();
}

void LEDViewport3D::applyGizmoRotateMode()
{
    gizmo.SetMode(GIZMO_MODE_ROTATE);
    showGizmoModeFeedback();
}

void LEDViewport3D::applyGizmoScaleMode()
{
    gizmo.SetMode(GIZMO_MODE_SCALE);
    showGizmoModeFeedback();
}

void LEDViewport3D::applyGizmoSkewMode()
{
    gizmo.SetMode(GIZMO_MODE_SKEW);
    showGizmoModeFeedback();
}

void LEDViewport3D::applyGizmoFreeroamMode()
{
    gizmo.SetMode(GIZMO_MODE_FREEROAM);
    showGizmoModeFeedback();
}

void LEDViewport3D::toggleGridSnapFromKeyboard()
{
    grid_snap_enabled = !grid_snap_enabled;
    gizmo.SetGridSnap(grid_snap_enabled, GridStepUnits());
    emit GridSnapChanged(grid_snap_enabled);
    update();
}

bool LEDViewport3D::hasDeletableControllerSelection() const
{
    if(selected_controller_idx < 0 || !controller_transforms ||
       selected_controller_idx >= (int)controller_transforms->size())
    {
        return false;
    }
    ControllerTransform* ctrl = (*controller_transforms)[selected_controller_idx].get();
    return ctrl && !ctrl->hidden_by_virtual;
}

bool LEDViewport3D::viewportCanFrameSelection() const
{
    if(display_planes && selected_display_plane_idx >= 0 &&
       selected_display_plane_idx < (int)display_planes->size() &&
       (*display_planes)[selected_display_plane_idx].get())
    {
        return true;
    }
    if(reference_points && selected_ref_point_idx >= 0 &&
       selected_ref_point_idx < (int)reference_points->size() &&
       (*reference_points)[selected_ref_point_idx].get())
    {
        return true;
    }
    if(hasDeletableControllerSelection())
    {
        return true;
    }
    if(scene_props_ && selected_scene_prop_idx_ >= 0 &&
       selected_scene_prop_idx_ < (int)scene_props_->size() &&
       (*scene_props_)[(size_t)selected_scene_prop_idx_].get())
    {
        return true;
    }
    return room_viewport_selected_;
}

bool LEDViewport3D::hasViewportSelectionForContextMenu() const
{
    return viewportCanFrameSelection();
}

void LEDViewport3D::showSelectionContextMenu(const QPoint& global_pos)
{
    QMenu menu(this);
    QAction* delete_act = menu.addAction(QStringLiteral("Delete controller"));
    delete_act->setEnabled(hasDeletableControllerSelection());

    QAction* frame_act = menu.addAction(QStringLiteral("Frame selection"));
    frame_act->setEnabled(viewportCanFrameSelection());

    menu.addSeparator();
    QAction* hint_move = menu.addAction(QStringLiteral("Gizmo: Move (W)"));
    hint_move->setEnabled(false);
    QAction* hint_rotate = menu.addAction(QStringLiteral("Gizmo: Rotate (E)"));
    hint_rotate->setEnabled(false);
    QAction* hint_scale = menu.addAction(QStringLiteral("Gizmo: Scale (R)"));
    hint_scale->setEnabled(false);
    QAction* hint_skew = menu.addAction(QStringLiteral("Gizmo: Skew (Y)"));
    hint_skew->setEnabled(false);
    QAction* hint_freeroam = menu.addAction(QStringLiteral("Gizmo: Freeroam (T)"));
    hint_freeroam->setEnabled(false);
    QAction* hint_snap = menu.addAction(QStringLiteral("Toggle grid snap (Q)"));
    hint_snap->setEnabled(false);

    QAction* chosen = menu.exec(global_pos);
    if(chosen == delete_act)
    {
        tryDeleteSelectedFromKeyboard();
    }
    else if(chosen == frame_act)
    {
        focusSelectionFromKeyboard();
    }
}

void LEDViewport3D::tryDeleteSelectedFromKeyboard()
{
    if(!hasDeletableControllerSelection())
    {
        return;
    }

    ControllerTransform* ctrl = (*controller_transforms)[selected_controller_idx].get();
    QString controller_name = QStringLiteral("Unknown");

    if(ctrl->controller)
    {
        controller_name = ControllerDisplay::FormatRgbControllerTitle(ctrl->controller);
    }
    else if(ctrl && ctrl->virtual_controller)
    {
        controller_name = QString::fromStdString(ctrl->virtual_controller->GetName());
    }

    const QMessageBox::StandardButton reply = QMessageBox::question(
        this,
        QStringLiteral("Delete Controller"),
        QStringLiteral("Are you sure you want to remove '%1' from the 3D view?").arg(controller_name),
        QMessageBox::Yes | QMessageBox::No);

    if(reply == QMessageBox::Yes)
    {
        emit ControllerDeleteRequested(selected_controller_idx);
    }
}

void LEDViewport3D::installViewportKeyboardShortcuts(QWidget* shortcut_scope)
{
    if(viewport_keyboard_shortcuts_installed_)
    {
        return;
    }

    QWidget* scope = shortcut_scope ? shortcut_scope : parentWidget();
    if(!scope)
    {
        return;
    }

    const auto add_key = [&](Qt::Key key, void (LEDViewport3D::*handler)()) {
        QShortcut* shortcut = new QShortcut(QKeySequence(key), scope);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        shortcut->setAutoRepeat(false);
        connect(shortcut, &QShortcut::activated, this, handler);
    };

    add_key(Qt::Key_W, &LEDViewport3D::applyGizmoMoveMode);
    add_key(Qt::Key_E, &LEDViewport3D::applyGizmoRotateMode);
    add_key(Qt::Key_R, &LEDViewport3D::applyGizmoScaleMode);
    add_key(Qt::Key_Y, &LEDViewport3D::applyGizmoSkewMode);
    add_key(Qt::Key_T, &LEDViewport3D::applyGizmoFreeroamMode);
    add_key(Qt::Key_Q, &LEDViewport3D::toggleGridSnapFromKeyboard);
    add_key(Qt::Key_Delete, &LEDViewport3D::tryDeleteSelectedFromKeyboard);
    add_key(Qt::Key_Backspace, &LEDViewport3D::tryDeleteSelectedFromKeyboard);
    add_key(Qt::Key_F, &LEDViewport3D::focusSelectionFromKeyboard);
    add_key(Qt::Key_Home, &LEDViewport3D::resetCameraFromKeyboard);

    viewport_keyboard_shortcuts_installed_ = true;
}

void LEDViewport3D::focusSelectionFromKeyboard()
{
    FocusSelectionInView();
}

void LEDViewport3D::resetCameraFromKeyboard()
{
    ResetCameraToDefault();
}

void LEDViewport3D::keyPressEvent(QKeyEvent *event)
{
    // W/E/R/Q/F/Home/Delete/Backspace are handled by installViewportKeyboardShortcuts
    // (WidgetWithChildrenShortcut) — do not duplicate them here.
    if(event->key() == Qt::Key_Escape)
    {
        ClearSelection();
        emit ControllerSelected(-1);
        emit ReferencePointSelected(-1);
        emit DisplayPlaneSelected(-1);
        event->accept();
        return;
    }

    QOpenGLWidget::keyPressEvent(event);
}

void LEDViewport3D::focusInEvent(QFocusEvent *event)
{
    QOpenGLWidget::focusInEvent(event);
}

int LEDViewport3D::PickController(const Ray3D& ray)
{
    if(!controller_transforms)
    {
        return -1;
    }

    float closest_distance = FLT_MAX;
    int closest_controller = -1;

    for(size_t i = 0; i < controller_transforms->size(); i++)
    {
        ControllerTransform* ctrl = (*controller_transforms)[i].get();
        if(!ctrl)
        {
            continue;
        }
        if(ctrl->hidden_by_virtual)
        {
            continue;
        }

        Vector3D min_bounds, max_bounds;
        CalculateControllerBounds(ctrl, min_bounds, max_bounds);

        const Vector3D led_center = ControllerLayout3D::GetLedLocalCenter(ctrl);
        const Vector3D center_offset = {
            -led_center.x,
            -led_center.y,
            -led_center.z
        };

        Vector3D local_corners[8] = {
            {min_bounds.x + center_offset.x, min_bounds.y + center_offset.y, min_bounds.z + center_offset.z},
            {max_bounds.x + center_offset.x, min_bounds.y + center_offset.y, min_bounds.z + center_offset.z},
            {min_bounds.x + center_offset.x, max_bounds.y + center_offset.y, min_bounds.z + center_offset.z},
            {max_bounds.x + center_offset.x, max_bounds.y + center_offset.y, min_bounds.z + center_offset.z},
            {min_bounds.x + center_offset.x, min_bounds.y + center_offset.y, max_bounds.z + center_offset.z},
            {max_bounds.x + center_offset.x, min_bounds.y + center_offset.y, max_bounds.z + center_offset.z},
            {min_bounds.x + center_offset.x, max_bounds.y + center_offset.y, max_bounds.z + center_offset.z},
            {max_bounds.x + center_offset.x, max_bounds.y + center_offset.y, max_bounds.z + center_offset.z}
        };

        /* Match effect / UpdateWorldPositions rotation (Rx×Ry×Rz), not display-plane Euler. */
        Vector3D world_min = Geometry3D::TransformLocalToWorldScaled(local_corners[0], ctrl->transform);
        Vector3D world_max = world_min;
        for(int corner = 1; corner < 8; corner++)
        {
            Vector3D world_corner = Geometry3D::TransformLocalToWorldScaled(local_corners[corner], ctrl->transform);
            if(world_corner.x < world_min.x)
            {
                world_min.x = world_corner.x;
            }
            if(world_corner.y < world_min.y)
            {
                world_min.y = world_corner.y;
            }
            if(world_corner.z < world_min.z)
            {
                world_min.z = world_corner.z;
            }
            if(world_corner.x > world_max.x)
            {
                world_max.x = world_corner.x;
            }
            if(world_corner.y > world_max.y)
            {
                world_max.y = world_corner.y;
            }
            if(world_corner.z > world_max.z)
            {
                world_max.z = world_corner.z;
            }
        }

        if(world_min.x > world_max.x) { float temp = world_min.x; world_min.x = world_max.x; world_max.x = temp; }
        if(world_min.y > world_max.y) { float temp = world_min.y; world_min.y = world_max.y; world_max.y = temp; }
        if(world_min.z > world_max.z) { float temp = world_min.z; world_min.z = world_max.z; world_max.z = temp; }

        float distance;
        if(RayBoxIntersect(ray, world_min, world_max, distance))
        {
            if(distance < closest_distance)
            {
                closest_distance = distance;
                closest_controller = (int)i;
            }
        }
    }

    return closest_controller;
}

bool LEDViewport3D::RayBoxIntersect(const Ray3D& ray,
                                   const Vector3D& box_min, const Vector3D& box_max, float& distance)
{
    float tmin = 0.0f;
    float tmax = FLT_MAX;

    for(int i = 0; i < 3; i++)
    {
        float box_min_val = (i == 0) ? box_min.x : (i == 1) ? box_min.y : box_min.z;
        float box_max_val = (i == 0) ? box_max.x : (i == 1) ? box_max.y : box_max.z;

        if(fabsf(ray.direction[i]) < 1e-6f)
        {
            if(ray.origin[i] < box_min_val || ray.origin[i] > box_max_val)
            {
                return false;
            }
        }
        else
        {
            float t1 = (box_min_val - ray.origin[i]) / ray.direction[i];
            float t2 = (box_max_val - ray.origin[i]) / ray.direction[i];

            if(t1 > t2) { float temp = t1; t1 = t2; t2 = temp; }

            tmin = fmaxf(tmin, t1);
            tmax = fminf(tmax, t2);

            if(tmin > tmax)
            {
                return false;
            }
        }
    }

    distance = tmin;
    return true;
}

bool LEDViewport3D::RaySphereIntersect(const Ray3D& ray,
                                       const Vector3D& sphere_center, float sphere_radius, float& distance)
{
    float oc[3] = {
        ray.origin[0] - sphere_center.x,
        ray.origin[1] - sphere_center.y,
        ray.origin[2] - sphere_center.z
    };

    float a = ray.direction[0] * ray.direction[0] +
              ray.direction[1] * ray.direction[1] +
              ray.direction[2] * ray.direction[2];

    float b = 2.0f * (oc[0] * ray.direction[0] +
                      oc[1] * ray.direction[1] +
                      oc[2] * ray.direction[2]);

    float c = oc[0] * oc[0] + oc[1] * oc[1] + oc[2] * oc[2] - sphere_radius * sphere_radius;

    float discriminant = b * b - 4.0f * a * c;

    if(discriminant < 0.0f)
    {
        return false;
    }

    float sqrt_discriminant = sqrtf(discriminant);
    float t1 = (-b - sqrt_discriminant) / (2.0f * a);
    float t2 = (-b + sqrt_discriminant) / (2.0f * a);

    if(t1 > 0.0f)
    {
        distance = t1;
        return true;
    }
    else if(t2 > 0.0f)
    {
        distance = t2;
        return true;
    }

    return false;
}

int LEDViewport3D::PickReferencePoint(const Ray3D& ray)
{
    if(!reference_points)
    {
        return -1;
    }

    int closest_ref_point = -1;
    float closest_distance = FLT_MAX;
    const float sphere_radius = 0.3f;

    for(unsigned int i = 0; i < reference_points->size(); i++)
    {
        VirtualReferencePoint3D* ref_point = (*reference_points)[i].get();
        if(!ref_point->IsVisible())
        {
            continue;
        }

        Vector3D pos = ref_point->GetPosition();
        float distance;

        if(RaySphereIntersect(ray, pos, sphere_radius, distance))
        {
            if(distance < closest_distance)
            {
                closest_distance = distance;
                closest_ref_point = (int)i;
            }
        }
    }

    return closest_ref_point;
}

int LEDViewport3D::PickDisplayPlane(const Ray3D& ray)
{
    if(!display_planes)
    {
        return -1;
    }

    float closest_distance = FLT_MAX;
    int closest_plane = -1;

    for(size_t i = 0; i < display_planes->size(); i++)
    {
        DisplayPlane3D* plane = (*display_planes)[i].get();
        if(!plane || !plane->IsVisible())
        {
            continue;
        }

        float width_units = MMToGridUnits(plane->GetWidthMM(), grid_scale_mm);
        float height_units = MMToGridUnits(plane->GetHeightMM(), grid_scale_mm);
        if(width_units <= 0.0f || height_units <= 0.0f)
        {
            continue;
        }

        float half_w = width_units * 0.5f;
        float half_h = height_units * 0.5f;

        Vector3D local_corners[4] = {
            { -half_w, -half_h, 0.0f },
            {  half_w, -half_h, 0.0f },
            {  half_w,  half_h, 0.0f },
            { -half_w,  half_h, 0.0f }
        };

        Vector3D world_corners[4];
        for(int corner = 0; corner < 4; ++corner)
        {
            world_corners[corner] = TransformLocalToWorld(local_corners[corner], plane->GetTransform());
        }

        Vector3D edge_u = Subtract(world_corners[1], world_corners[0]);
        Vector3D edge_v = Subtract(world_corners[3], world_corners[0]);
        Vector3D normal = CrossVec(edge_u, edge_v);
        float normal_len = sqrtf(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
        if(normal_len < 1e-6f)
        {
            continue;
        }
        normal.x /= normal_len;
        normal.y /= normal_len;
        normal.z /= normal_len;

        float denom = normal.x * ray.direction[0] + normal.y * ray.direction[1] + normal.z * ray.direction[2];
        if(fabsf(denom) < 1e-6f)
        {
            continue;
        }

        Vector3D diff0 = { world_corners[0].x - ray.origin[0],
                           world_corners[0].y - ray.origin[1],
                           world_corners[0].z - ray.origin[2] };
        float t = (diff0.x * normal.x + diff0.y * normal.y + diff0.z * normal.z) / denom;
        if(t < 0.0f)
        {
            continue;
        }

        Vector3D hit = { ray.origin[0] + ray.direction[0] * t,
                         ray.origin[1] + ray.direction[1] * t,
                         ray.origin[2] + ray.direction[2] * t };

        Vector3D hit_vec = Subtract(hit, world_corners[0]);
        float dot00 = DotVec(edge_u, edge_u);
        float dot01 = DotVec(edge_u, edge_v);
        float dot11 = DotVec(edge_v, edge_v);
        float dot20 = DotVec(hit_vec, edge_u);
        float dot21 = DotVec(hit_vec, edge_v);
        float denom_uv = dot00 * dot11 - dot01 * dot01;
        if(fabsf(denom_uv) < 1e-6f)
        {
            continue;
        }

        float u = (dot11 * dot20 - dot01 * dot21) / denom_uv;
        float v = (dot00 * dot21 - dot01 * dot20) / denom_uv;

        constexpr float kPlanePickPad = 0.04f;
        if(u >= -kPlanePickPad && u <= 1.0f + kPlanePickPad
           && v >= -kPlanePickPad && v <= 1.0f + kPlanePickPad)
        {
            if(t < closest_distance)
            {
                closest_distance = t;
                closest_plane = (int)i;
            }
        }
    }

    return closest_plane;
}

