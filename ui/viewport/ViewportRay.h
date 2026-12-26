// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef VIEWPORTRAY_H
#define VIEWPORTRAY_H

#include "LEDPosition3D.h"

#include <cmath>

struct ViewportFrame;

/** The line under the mouse, from the camera into the room. The direction is one unit long. */
struct Ray3D
{
    Vector3D origin{0.0f, 0.0f, 0.0f};
    Vector3D direction{0.0f, 0.0f, -1.0f};
};

/** What picking (LEDViewport3D) and the gizmo share. */
namespace ViewportRay
{
inline Vector3D Add(const Vector3D& a, const Vector3D& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

inline Vector3D Subtract(const Vector3D& a, const Vector3D& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Vector3D Times(const Vector3D& a, float by)
{
    return {a.x * by, a.y * by, a.z * by};
}

inline float Dot(const Vector3D& a, const Vector3D& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vector3D Cross(const Vector3D& a, const Vector3D& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline float Length(const Vector3D& a)
{
    return std::sqrt(Dot(a, a));
}

inline Vector3D PointAt(const Ray3D& ray, float distance)
{
    return Add(ray.origin, Times(ray.direction, distance));
}

/** Window coords: origin bottom-left. In layout space: the room's turntable is undone. */
bool ThroughWindow(const ViewportFrame& frame, int win_x, int win_y, Ray3D& ray);

/** These say how far along the ray the hit is; false when it misses or lies behind the camera. */
bool HitsBox(const Ray3D& ray, const Vector3D& lo, const Vector3D& hi, float& distance);
bool HitsSphere(const Ray3D& ray, const Vector3D& centre, float radius, float& distance);
bool HitsPlane(const Ray3D& ray, const Vector3D& point, const Vector3D& normal, float& distance);

/** How far along an axis (one unit long) the ray passes closest to it. False when they run side by side. */
bool AlongAxis(const Ray3D& ray, const Vector3D& origin, const Vector3D& axis, float& along);
}

#endif
