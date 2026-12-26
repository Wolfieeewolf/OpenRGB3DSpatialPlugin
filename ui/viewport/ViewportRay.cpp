// SPDX-License-Identifier: GPL-2.0-or-later

#include "viewport/ViewportRay.h"
#include "viewport/ViewportMath.h"

#include <algorithm>
#include <cfloat>

namespace ViewportRay
{
bool ThroughWindow(const ViewportFrame& frame, int win_x, int win_y, Ray3D& ray)
{
    Vector3D near_point{};
    Vector3D far_point{};
    if(!ViewportMath::UnprojectWindow(frame.scene, frame.projection, frame.viewport, (float)win_x, (float)win_y, 0.0f,
                                      near_point.x, near_point.y, near_point.z)
       || !ViewportMath::UnprojectWindow(frame.scene, frame.projection, frame.viewport, (float)win_x, (float)win_y,
                                         1.0f, far_point.x, far_point.y, far_point.z))
    {
        return false;
    }
    const Vector3D line = Subtract(far_point, near_point);
    const float length = Length(line);
    if(length <= 1e-6f)
    {
        return false;
    }
    ray.origin = near_point;
    ray.direction = Times(line, 1.0f / length);
    return true;
}

/* Narrow where the ray is inside the box to where it is between two of its sides. */
static bool ClipToSides(float origin, float direction, float lo, float hi, float& enter, float& leave)
{
    if(std::fabs(direction) < 1e-6f)
    {
        return origin >= lo && origin <= hi;
    }
    const float a = (lo - origin) / direction;
    const float b = (hi - origin) / direction;
    enter = std::max(enter, std::min(a, b));
    leave = std::min(leave, std::max(a, b));
    return enter <= leave;
}

bool HitsBox(const Ray3D& ray, const Vector3D& lo, const Vector3D& hi, float& distance)
{
    float enter = 0.0f;
    float leave = FLT_MAX;
    if(!ClipToSides(ray.origin.x, ray.direction.x, lo.x, hi.x, enter, leave)
       || !ClipToSides(ray.origin.y, ray.direction.y, lo.y, hi.y, enter, leave)
       || !ClipToSides(ray.origin.z, ray.direction.z, lo.z, hi.z, enter, leave))
    {
        return false;
    }
    distance = enter;
    return true;
}

bool HitsSphere(const Ray3D& ray, const Vector3D& centre, float radius, float& distance)
{
    const Vector3D to_ray = Subtract(ray.origin, centre);
    const float b = Dot(to_ray, ray.direction);
    const float inside = b * b - Dot(to_ray, to_ray) + radius * radius;
    if(inside < 0.0f)
    {
        return false;
    }
    const float half = std::sqrt(inside);
    distance = (-b - half > 0.0f) ? -b - half : -b + half;
    return distance > 0.0f;
}

bool HitsPlane(const Ray3D& ray, const Vector3D& point, const Vector3D& normal, float& distance)
{
    const float facing = Dot(normal, ray.direction);
    if(std::fabs(facing) < 1e-6f)
    {
        return false;
    }
    distance = Dot(normal, Subtract(point, ray.origin)) / facing;
    return distance > 0.0f;
}

bool AlongAxis(const Ray3D& ray, const Vector3D& origin, const Vector3D& axis, float& along)
{
    const Vector3D gap = Subtract(origin, ray.origin);
    const float together = Dot(axis, ray.direction);
    const float apart = 1.0f - together * together;
    if(apart < 1e-6f)
    {
        return false;
    }
    along = (together * Dot(ray.direction, gap) - Dot(axis, gap)) / apart;
    return true;
}
}
