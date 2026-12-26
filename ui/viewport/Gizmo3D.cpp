// SPDX-License-Identifier: GPL-2.0-or-later

#include "Gizmo3D.h"
#include "viewport/ViewportMath.h"

#include <QMouseEvent>

#include <algorithm>
#include <cfloat>
#include <cmath>

using namespace ViewportRay;

static constexpr float kPi = 3.14159265f;
static constexpr float kDragSlopPx = 3.0f;
static constexpr float kTurnSnapDegrees = 15.0f;
static constexpr float kSmallestScale = 0.05f;
static constexpr float kMostShear = 2.0f;

static Vector3D AxisDirection(int axis)
{
    return {axis == 0 ? 1.0f : 0.0f, axis == 1 ? 1.0f : 0.0f, axis == 2 ? 1.0f : 0.0f};
}

static float& Component(Vector3D& v, GizmoAxis axis)
{
    return (axis == GIZMO_AXIS_X) ? v.x : (axis == GIZMO_AXIS_Y) ? v.y : v.z;
}

/* 0 to 360. */
static float WholeTurn(float degrees)
{
    const float left = std::fmod(degrees, 360.0f);
    return left < 0.0f ? left + 360.0f : left;
}

void Gizmo3D::SetMode(GizmoMode mode)
{
    CancelDrag();
    mode_ = mode;
}

void Gizmo3D::SetTarget(Transform3D* target)
{
    target_ = target;
    volume_ = nullptr;
    if(target)
    {
        position_ = target->position;
    }
}

void Gizmo3D::SetTarget(EffectVolume3D* target)
{
    SetTarget(&target->transform);
    volume_ = target;
}

void Gizmo3D::ClearTarget()
{
    CancelDrag();
    target_ = nullptr;
    volume_ = nullptr;
}

void Gizmo3D::CancelDrag()
{
    dragging_ = false;
    centre_pressed_ = false;
    selected_axis_ = GIZMO_AXIS_NONE;
    hover_axis_ = GIZMO_AXIS_NONE;
    turned_degrees_ = 0.0f;
    snap_left_over_degrees_ = 0.0f;
    rotate_snap_active_ = false;
}

void Gizmo3D::SetGridSnap(bool enabled, float step)
{
    grid_snap_enabled_ = enabled && step > 0.0f;
    grid_step_ = step;
}

void Gizmo3D::SetSize(float object_radius, float view_height)
{
    const float smallest = view_height * 0.06f;
    size_ = object_radius > 0.0f ? std::clamp(object_radius * 0.85f, smallest, view_height * 0.40f)
                                 : view_height * 0.072f;

    /* Thick enough to see and to grab, however large the room. About a pixel on a full-size view. */
    const float px = view_height / 900.0f;
    shaft_radius_ = std::clamp(size_ * 0.018f, 1.0f * px, 3.0f * px);
    tip_radius_ = std::clamp(size_ * 0.055f, 4.0f * px, 9.0f * px);
    centre_half_ = std::clamp(size_ * 0.075f, 4.5f * px, 9.0f * px);
    grab_radius_ = std::clamp(size_ * 0.16f, 8.0f * px, 14.0f * px);
}

GizmoAxis Gizmo3D::PickAxis(const Ray3D& ray) const
{
    float distance = 0.0f;
    if(HitsSphere(ray, position_, grab_radius_, distance))
    {
        return GIZMO_AXIS_CENTER;
    }

    if(mode_ == GIZMO_MODE_FREEROAM)
    {
        const Vector3D lo = {position_.x - grab_radius_, position_.y, position_.z - grab_radius_};
        const Vector3D hi = {position_.x + grab_radius_, position_.y + size_ + grab_radius_, position_.z + grab_radius_};
        return HitsBox(ray, lo, hi, distance) ? GIZMO_AXIS_CENTER : GIZMO_AXIS_NONE;
    }

    float closest = FLT_MAX;
    GizmoAxis picked = GIZMO_AXIS_NONE;
    for(int axis = 0; axis < 3; ++axis)
    {
        const Vector3D direction = AxisDirection(axis);
        bool hit = false;
        if(mode_ == GIZMO_MODE_ROTATE)
        {
            hit = HitsPlane(ray, position_, direction, distance)
                  && std::fabs(Length(Subtract(PointAt(ray, distance), position_)) - size_) <= grab_radius_;
        }
        else
        {
            const Vector3D grab = {grab_radius_, grab_radius_, grab_radius_};
            const Vector3D around = Subtract(grab, Times(direction, grab_radius_));
            hit = HitsBox(ray, Subtract(position_, around), Add(Add(position_, around), Times(direction, size_)),
                          distance);
        }
        if(hit && distance < closest)
        {
            closest = distance;
            picked = (GizmoAxis)axis;
        }
    }
    return picked;
}

bool Gizmo3D::RingAngle(const Ray3D& ray, float& angle) const
{
    float distance = 0.0f;
    if(!HitsPlane(ray, position_, drag_axis_, distance))
    {
        return false;
    }
    /* Counted the way that axis turns: Y to Z about X, Z to X about Y, X to Y about Z. */
    const Vector3D hit = Subtract(PointAt(ray, distance), position_);
    angle = (selected_axis_ == GIZMO_AXIS_X)   ? std::atan2(hit.z, hit.y)
            : (selected_axis_ == GIZMO_AXIS_Y) ? std::atan2(hit.x, hit.z)
                                               : std::atan2(hit.y, hit.x);
    return true;
}

void Gizmo3D::BeginDrag(GizmoAxis axis, const Ray3D& ray, const ViewportFrame& frame)
{
    dragging_ = true;
    centre_pressed_ = false;
    selected_axis_ = axis;
    drag_position_ = target_->position;
    drag_scale_ = target_->scale;
    if(volume_)
    {
        drag_shear_ = {volume_->shear_xy, volume_->shear_xz, volume_->shear_yz};
    }

    const float* m = frame.scene.m;
    if(mode_ == GIZMO_MODE_FREEROAM)
    {
        /* Across the view, at the object's distance. */
        drag_plane_normal_ = {m[2], m[6], m[10]};
        drag_grab_ = {0.0f, 0.0f, 0.0f};
        float distance = 0.0f;
        if(HitsPlane(ray, position_, drag_plane_normal_, distance))
        {
            drag_grab_ = Subtract(PointAt(ray, distance), position_);
        }
        return;
    }

    /* Dragging the middle in Size: to the right on screen is larger. */
    drag_axis_ = (axis == GIZMO_AXIS_CENTER) ? Vector3D{m[0], m[4], m[8]} : AxisDirection(axis);
    if(mode_ == GIZMO_MODE_ROTATE)
    {
        ring_start_angle_ = 0.0f;
        RingAngle(ray, ring_start_angle_);
        ring_angle_ = ring_start_angle_;
        turned_degrees_ = 0.0f;
        snap_left_over_degrees_ = 0.0f;
        return;
    }
    drag_along_ = 0.0f;
    AlongAxis(ray, position_, drag_axis_, drag_along_);
}

bool Gizmo3D::HandleMousePress(const QMouseEvent* event, int win_x, int win_y, const ViewportFrame& frame)
{
    Ray3D ray;
    if(!target_ || !ThroughWindow(frame, win_x, win_y, ray))
    {
        return false;
    }
    last_win_pos_ = QPoint(win_x, win_y);

    const GizmoAxis axis = PickAxis(ray);
    if(axis == GIZMO_AXIS_NONE)
    {
        return false;
    }
    rotate_snap_active_ = mode_ == GIZMO_MODE_ROTATE
                          && (rotate_snap_enabled_ || (event->modifiers() & Qt::ShiftModifier));
    BeginDrag(axis, ray, frame);
    if(axis == GIZMO_AXIS_CENTER)
    {
        /* A click or the start of a drag: known once the mouse moves. */
        dragging_ = false;
        centre_pressed_ = true;
    }
    return true;
}

bool Gizmo3D::HandleMouseMove(const QMouseEvent* event, int win_x, int win_y, const ViewportFrame& frame)
{
    Ray3D ray;
    if(!target_ || !ThroughWindow(frame, win_x, win_y, ray))
    {
        return false;
    }

    if(centre_pressed_)
    {
        const float moved = std::hypot((float)(win_x - last_win_pos_.x()), (float)(win_y - last_win_pos_.y()));
        if(moved < kDragSlopPx * device_pixel_ratio_)
        {
            return false;
        }
        if(mode_ != GIZMO_MODE_FREEROAM && !(mode_ == GIZMO_MODE_SCALE && volume_))
        {
            CancelDrag(); /* the middle does nothing else in this tool */
            return true;
        }
        dragging_ = true;
        centre_pressed_ = false;
    }

    if(dragging_)
    {
        rotate_snap_active_ = mode_ == GIZMO_MODE_ROTATE
                              && (rotate_snap_enabled_ || (event->modifiers() & Qt::ShiftModifier));
        Drag(ray, win_x, win_y);
        last_win_pos_ = QPoint(win_x, win_y);
        return true;
    }
    hover_axis_ = PickAxis(ray);
    return false;
}

bool Gizmo3D::HandleMouseRelease()
{
    if(centre_pressed_)
    {
        SetMode((GizmoMode)((mode_ + 1) % (GIZMO_MODE_FREEROAM + 1)));
        return true;
    }
    const bool was_dragging = dragging_;
    CancelDrag();
    return was_dragging;
}

void Gizmo3D::Drag(const Ray3D& ray, int win_x, int win_y)
{
    if(mode_ == GIZMO_MODE_ROTATE)
    {
        DragTurn(ray, win_x, win_y);
        return;
    }
    if(mode_ == GIZMO_MODE_FREEROAM)
    {
        float distance = 0.0f;
        if(HitsPlane(ray, drag_position_, drag_plane_normal_, distance))
        {
            MoveTo(Subtract(PointAt(ray, distance), drag_grab_));
        }
        return;
    }

    float along = 0.0f;
    if(!AlongAxis(ray, drag_position_, drag_axis_, along))
    {
        return;
    }
    along -= drag_along_;
    if(mode_ == GIZMO_MODE_MOVE)
    {
        MoveTo(Add(drag_position_, Times(drag_axis_, along)));
    }
    else if(volume_ && mode_ == GIZMO_MODE_SCALE)
    {
        DragSize(along);
    }
    else if(volume_)
    {
        DragSkew(along);
    }
}

void Gizmo3D::MoveTo(const Vector3D& position)
{
    Vector3D to = position;
    if(grid_snap_enabled_)
    {
        to = {std::round(to.x / grid_step_) * grid_step_, std::round(to.y / grid_step_) * grid_step_,
              std::round(to.z / grid_step_) * grid_step_};
    }
    target_->position = to;
    position_ = to;
}

void Gizmo3D::DragTurn(const Ray3D& ray, int win_x, int win_y)
{
    float degrees = 0.0f;
    float angle = 0.0f;
    if(RingAngle(ray, angle))
    {
        degrees = std::remainder(angle - ring_angle_, 2.0f * kPi) * 180.0f / kPi;
        ring_angle_ = angle;
    }
    else
    {
        /* The ring is edge-on: half a degree a pixel. */
        const int moved = (selected_axis_ == GIZMO_AXIS_X) ? win_y - last_win_pos_.y() : win_x - last_win_pos_.x();
        degrees = 0.5f * (float)moved / device_pixel_ratio_;
    }

    if(rotate_snap_active_)
    {
        const float total = snap_left_over_degrees_ + degrees;
        degrees = std::trunc(total / kTurnSnapDegrees) * kTurnSnapDegrees;
        snap_left_over_degrees_ = total - degrees;
    }
    else
    {
        snap_left_over_degrees_ = 0.0f;
    }
    Turn(degrees);
}

void Gizmo3D::Turn(float degrees)
{
    Rotation3D& rotation = target_->rotation;
    float& turned = (selected_axis_ == GIZMO_AXIS_X)   ? rotation.x
                    : (selected_axis_ == GIZMO_AXIS_Y) ? rotation.y
                                                       : rotation.z;
    turned = WholeTurn(turned + degrees);
    turned_degrees_ = std::fmod(turned_degrees_ + degrees, 360.0f);
}

void Gizmo3D::DragSize(float along)
{
    Vector3D scale = drag_scale_;
    if(selected_axis_ == GIZMO_AXIS_CENTER)
    {
        const float middle = std::max(kSmallestScale, (scale.x + scale.y + scale.z) / 3.0f);
        scale = Times(scale, std::max(kSmallestScale, middle + along) / middle);
    }
    else
    {
        Component(scale, selected_axis_) += along;
    }
    target_->scale = {std::max(kSmallestScale, scale.x), std::max(kSmallestScale, scale.y),
                      std::max(kSmallestScale, scale.z)};
}

void Gizmo3D::DragSkew(float along)
{
    /* As far as the volume is large leans it by one. */
    const float lean = along / std::max({kSmallestScale, drag_scale_.x, drag_scale_.y, drag_scale_.z});
    Vector3D shear = drag_shear_;
    float& changed = (selected_axis_ == GIZMO_AXIS_X) ? shear.x : (selected_axis_ == GIZMO_AXIS_Y) ? shear.z : shear.y;
    changed = std::clamp(changed + lean, -kMostShear, kMostShear);
    volume_->shear_xy = shear.x;
    volume_->shear_xz = shear.y;
    volume_->shear_yz = shear.z;
}
