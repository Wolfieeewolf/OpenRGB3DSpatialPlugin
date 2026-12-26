// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GIZMO3D_H
#define GIZMO3D_H

#include <QPoint>

#include <vector>

#include "EffectVolume3D.h"
#include "LEDPosition3D.h"
#include "viewport/ViewportRay.h"

enum GizmoMode
{
    GIZMO_MODE_MOVE     = 0,
    GIZMO_MODE_ROTATE   = 1,
    GIZMO_MODE_SCALE    = 2,
    GIZMO_MODE_SKEW     = 3,
    GIZMO_MODE_FREEROAM = 4
};

enum GizmoAxis
{
    GIZMO_AXIS_NONE     = -1,
    GIZMO_AXIS_X        = 0,
    GIZMO_AXIS_Y        = 1,
    GIZMO_AXIS_Z        = 2,
    GIZMO_AXIS_CENTER   = 3
};

class QMouseEvent;
struct ViewportFrame;

/** What to draw, around the gizmo's own middle. Vertices are x y z r g b. */
struct GizmoDrawMesh
{
    std::vector<float> triangles;
    std::vector<float> lines;   /* the turn readout's arc */
};

/** The handles on the selected object: move, turn, size, skew and free move. */
class Gizmo3D
{
public:
    void SetMode(GizmoMode mode);
    void SetTarget(Transform3D* target);
    /** An effect's volume: the only thing Size and Skew work on. */
    void SetTarget(EffectVolume3D* target);
    void ClearTarget();
    /** Drop in-progress drag/hover so a retarget cannot keep writing the old gesture. */
    void CancelDrag();
    void SetDevicePixelRatio(float ratio) { device_pixel_ratio_ = ratio; }
    void SetGridSnap(bool enabled, float step);
    /** Snap turning to 15 degrees. Holding Shift does too. */
    void SetRotateSnapEnabled(bool enabled) { rotate_snap_enabled_ = enabled; }
    /** Fit the handles to the object (its half size; 0 = the same size on screen always), kept between a
        small and a large part of the view. view_height: how much of the room the view shows, top to
        bottom, at the gizmo's distance. */
    void SetSize(float object_radius, float view_height);

    bool HandleMousePress(const QMouseEvent* event, int win_x, int win_y, const ViewportFrame& frame);
    bool HandleMouseMove(const QMouseEvent* event, int win_x, int win_y, const ViewportFrame& frame);
    bool HandleMouseRelease();

    void BuildDrawMesh(GizmoDrawMesh& mesh) const;

    bool IsActive() const { return target_ != nullptr; }
    bool IsDragging() const { return dragging_; }
    GizmoAxis GetSelectedAxis() const { return selected_axis_; }
    GizmoAxis GetHoverAxis() const { return hover_axis_; }
    GizmoMode GetMode() const { return mode_; }
    float GetRotateAccumDegrees() const { return turned_degrees_; }
    bool IsRotateSnapActive() const { return rotate_snap_active_; }
    const Vector3D& GetPosition() const { return position_; }

private:
    GizmoAxis PickAxis(const Ray3D& ray) const;
    void BeginDrag(GizmoAxis axis, const Ray3D& ray, const ViewportFrame& frame);
    void Drag(const Ray3D& ray, int win_x, int win_y);
    void DragTurn(const Ray3D& ray, int win_x, int win_y);
    void DragSize(float along);
    void DragSkew(float along);
    void MoveTo(const Vector3D& position);
    void Turn(float degrees);
    /** Where on the ring being turned the ray points, in radians. False when the ring is seen edge-on. */
    bool RingAngle(const Ray3D& ray, float& angle) const;

    void AppendArrows(GizmoDrawMesh& mesh) const;
    void AppendRings(GizmoDrawMesh& mesh) const;
    void AppendSizeArms(GizmoDrawMesh& mesh) const;
    void AppendSkewArms(GizmoDrawMesh& mesh) const;
    void AppendFreeMove(GizmoDrawMesh& mesh) const;
    /** The handle's colour: lit under the mouse, dimmed when another one is. */
    Vector3D HandleColor(GizmoAxis axis) const;

    GizmoMode       mode_ = GIZMO_MODE_MOVE;
    GizmoAxis       selected_axis_ = GIZMO_AXIS_NONE;
    GizmoAxis       hover_axis_ = GIZMO_AXIS_NONE;
    bool            dragging_ = false;
    bool            centre_pressed_ = false;   /* a click there goes to the next tool */

    Transform3D*    target_ = nullptr;
    EffectVolume3D* volume_ = nullptr;         /* the same object, when it is a volume */
    Vector3D        position_{0.0f, 0.0f, 0.0f};

    float           device_pixel_ratio_ = 1.0f;
    QPoint          last_win_pos_;

    /* Sizes in the room, worked out by SetSize. */
    float           size_ = 1.5f;
    float           shaft_radius_ = 0.03f;
    float           tip_radius_ = 0.08f;
    float           centre_half_ = 0.1f;
    float           grab_radius_ = 0.2f;

    bool            grid_snap_enabled_ = false;
    float           grid_step_ = 1.0f;
    bool            rotate_snap_enabled_ = false;
    bool            rotate_snap_active_ = false;

    /* The drag, from where it began. */
    Vector3D        drag_axis_{1.0f, 0.0f, 0.0f};
    float           drag_along_ = 0.0f;
    Vector3D        drag_position_{0.0f, 0.0f, 0.0f};
    Vector3D        drag_scale_{1.0f, 1.0f, 1.0f};
    Vector3D        drag_shear_{0.0f, 0.0f, 0.0f};   /* xy, xz, yz */
    Vector3D        drag_plane_normal_{0.0f, 1.0f, 0.0f};
    Vector3D        drag_grab_{0.0f, 0.0f, 0.0f};    /* from the middle to where it was grabbed */
    float           ring_start_angle_ = 0.0f;
    float           ring_angle_ = 0.0f;
    float           turned_degrees_ = 0.0f;
    float           snap_left_over_degrees_ = 0.0f;
};

#endif
