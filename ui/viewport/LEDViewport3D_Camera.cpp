// SPDX-License-Identifier: GPL-2.0-or-later

#include "LEDViewport3D.h"
#include "viewport/ViewportMath.h"

#include <algorithm>
#include <cmath>

static constexpr float kPi = 3.14159265f;

ViewportFrame LEDViewport3D::BuildViewportFrame() const
{
    ViewportFrame frame;
    const int fb_w = std::max(1, qRound(width() * devicePixelRatioF()));
    const int fb_h = std::max(1, qRound(height() * devicePixelRatioF()));
    frame.viewport[0] = 0;
    frame.viewport[1] = 0;
    frame.viewport[2] = fb_w;
    frame.viewport[3] = fb_h;

    const float aspect = (float)fb_w / (float)fb_h;
    frame.projection = ViewportMath::Perspective(ViewportMath::kCameraFovyDegrees,
                                                 aspect,
                                                 ViewportMath::kCameraNear,
                                                 ViewportMath::kCameraFar);

    const float pitch_rad = camera_pitch * kPi / 180.0f;
    const float yaw_rad = camera_yaw * kPi / 180.0f;
    const float cos_pitch = std::cos(pitch_rad);
    const Vector3D eye = {
        camera_target_x + camera_distance * cos_pitch * std::cos(yaw_rad),
        camera_target_y + camera_distance * std::sin(pitch_rad),
        camera_target_z + camera_distance * cos_pitch * std::sin(yaw_rad),
    };
    const Vector3D center = {camera_target_x, camera_target_y, camera_target_z};
    const Vector3D up = {0.0f, 1.0f, 0.0f};
    frame.view = ViewportMath::LookAt(eye, center, up);
    frame.scene = ViewportMath::Multiply(frame.view, roomTurntableMatrix());
    return frame;
}

ViewportMat4 LEDViewport3D::roomTurntableMatrix() const
{
    using namespace ViewportMath;
    const Vector3D extents = GetRoomExtents();
    const Vector3D middle = {extents.x * 0.5f, extents.y * 0.5f, extents.z * 0.5f};
    return Multiply(Translation(middle.x, middle.y, middle.z),
                    Multiply(RotationY(room_turntable_yaw_deg),
                             Multiply(RotationX(room_turntable_pitch_deg), Translation(-middle.x, -middle.y, -middle.z))));
}

bool LEDViewport3D::pickRoomVolume(const Ray3D& ray) const
{
    float distance = 0.0f;
    return ViewportRay::HitsBox(ray, {0.0f, 0.0f, 0.0f}, GetRoomExtents(), distance);
}

float LEDViewport3D::ViewHeightAt(const Vector3D& point) const
{
    const ViewportFrame frame = BuildViewportFrame();
    const float* m = frame.scene.m;
    const float depth = std::fabs(m[2] * point.x + m[6] * point.y + m[10] * point.z + m[14]);
    return 2.0f * std::max(0.01f, depth) * std::tan(ViewportMath::kCameraFovyDegrees * 0.5f * kPi / 180.0f);
}

void LEDViewport3D::zoomBy(float factor)
{
    camera_distance = std::clamp(camera_distance * factor, 1.0f, 50000.0f);
    update();
}

void LEDViewport3D::lookAt(const Vector3D& at, float span)
{
    const float distance = std::max(span, 1.5f) * 0.55f
                           / std::tan(ViewportMath::kCameraFovyDegrees * 0.5f * kPi / 180.0f);
    SetCamera(std::clamp(distance, 2.0f, 50000.0f), 45.0f, 30.0f, at.x, at.y, at.z);
}

void LEDViewport3D::clearSceneObjectSelection()
{
    selected_controller_indices.clear();
    selected_controller_idx = -1;
    selected_display_plane_idx = -1;
    selected_scene_prop_idx_ = -1;
    selected_ref_point_idx = -1;
    effect_volume_active_ = false;
    effect_volume_grid_.reset();
    gizmo.ClearTarget();
}

void LEDViewport3D::selectRoomViewport()
{
    clearSceneObjectSelection();
    if(room_viewport_selected_)
    {
        return;
    }

    room_viewport_selected_ = true;
    emit RoomViewportSelected(true);
    emit SceneObjectSelected();
    update();
}

void LEDViewport3D::deselectRoomViewport()
{
    if(!room_viewport_selected_)
    {
        return;
    }
    room_viewport_selected_ = false;
    emit RoomViewportSelected(false);
    update();
}

void LEDViewport3D::selectNothing()
{
    ClearSelection();
    emit SceneObjectSelected();
}

void LEDViewport3D::FrameBox(const Bounds3D& box, const Vector3D& target, float yaw, float pitch, float margin)
{
    const float dx = box.hi.x - box.lo.x;
    const float dy = box.hi.y - box.lo.y;
    const float dz = box.hi.z - box.lo.z;
    const float radius = std::max(1.0f, 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz));
    /* Before the first layout the size is meaningless: frame for a square view until then. */
    const bool laid_out = width() >= 50 && height() >= 50;
    const float aspect = laid_out ? static_cast<float>(width()) / static_cast<float>(height()) : 1.0f;
    const float half_v = ViewportMath::kCameraFovyDegrees * 0.5f * kPi / 180.0f;
    const float half_h = std::atan(std::tan(half_v) * aspect);
    SetCamera(radius / std::sin(std::min(half_v, half_h)) * margin, yaw, pitch, target.x, target.y, target.z);
}

void LEDViewport3D::ResetCameraToDefault()
{
    const Vector3D extents = GetRoomExtents();
    room_turntable_yaw_deg = 0.0f;
    room_turntable_pitch_deg = 0.0f;
    deselectRoomViewport();
    lookAt({extents.x * 0.5f, extents.y * 0.5f, extents.z * 0.5f},
           std::max({extents.x, extents.y, extents.z}) * 1.15f);
}

void LEDViewport3D::clearCameraDragState()
{
    dragging_rotate = false;
    dragging_pan = false;
    dragging_grab = false;
    dragging_room_turntable = false;
}

void LEDViewport3D::showGizmoModeFeedback()
{
    gizmo_mode_feedback_timer_.start(1200);
    update();
    emit GizmoModeChanged((int)gizmo.GetMode());
}

void LEDViewport3D::SetGizmoMode(int mode)
{
    if(mode < GIZMO_MODE_MOVE || mode > GIZMO_MODE_FREEROAM || (int)gizmo.GetMode() == mode)
    {
        return;
    }
    gizmo.SetMode((GizmoMode)mode);
    showGizmoModeFeedback();
}

int LEDViewport3D::GizmoModeValue() const
{
    return (int)gizmo.GetMode();
}

QString LEDViewport3D::GizmoModeName(int mode)
{
    switch(mode)
    {
        case GIZMO_MODE_ROTATE:   return tr("Turn");
        case GIZMO_MODE_SCALE:    return tr("Size");
        case GIZMO_MODE_SKEW:     return tr("Skew");
        case GIZMO_MODE_FREEROAM: return tr("Free move");
        default:                  return tr("Move");
    }
}
