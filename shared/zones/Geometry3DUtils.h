// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GEOMETRY3DUTILS_H
#define GEOMETRY3DUTILS_H

#include "LEDPosition3D.h"
#include <algorithm>
#include <cmath>

namespace Geometry3D
{
    inline void ComputeRotationMatrix(const Rotation3D& rotation_deg, float matrix[9])
    {
        const float deg_to_rad = 3.14159265359f / 180.0f;
        float rx = rotation_deg.x * deg_to_rad;
        float ry = rotation_deg.y * deg_to_rad;
        float rz = rotation_deg.z * deg_to_rad;

        float cx = cosf(rx), sx = sinf(rx);
        float cy = cosf(ry), sy = sinf(ry);
        float cz = cosf(rz), sz = sinf(rz);

        matrix[0] = cy * cz;
        matrix[1] = -cy * sz;
        matrix[2] = sy;

        matrix[3] = cx * sz + sx * sy * cz;
        matrix[4] = cx * cz - sx * sy * sz;
        matrix[5] = -sx * cy;

        matrix[6] = sx * sz - cx * sy * cz;
        matrix[7] = sx * cz + cx * sy * sz;
        matrix[8] = cx * cy;
    }

    inline Vector3D RotateVector(const Vector3D& v, const float matrix[9])
    {
        Vector3D result;
        result.x = matrix[0] * v.x + matrix[1] * v.y + matrix[2] * v.z;
        result.y = matrix[3] * v.x + matrix[4] * v.y + matrix[5] * v.z;
        result.z = matrix[6] * v.x + matrix[7] * v.y + matrix[8] * v.z;
        return result;
    }

    /** Matches controller LED layout (matrix rotation + scale). */
    inline Vector3D TransformLocalToWorldScaled(const Vector3D& local_pos, const Transform3D& transform)
    {
        const Vector3D scaled = {
            local_pos.x * transform.scale.x,
            local_pos.y * transform.scale.y,
            local_pos.z * transform.scale.z,
        };

        float rotation_matrix[9];
        ComputeRotationMatrix(transform.rotation, rotation_matrix);
        const Vector3D rotated = RotateVector(scaled, rotation_matrix);

        return {
            rotated.x + transform.position.x,
            rotated.y + transform.position.y,
            rotated.z + transform.position.z,
        };
    }

    /** Inverse of TransformLocalToWorldScaled (controller-local grid units). */
    inline Vector3D TransformWorldToLocalScaled(const Vector3D& world_pos, const Transform3D& transform)
    {
        const Vector3D translated = {
            world_pos.x - transform.position.x,
            world_pos.y - transform.position.y,
            world_pos.z - transform.position.z,
        };

        float rotation_matrix[9];
        ComputeRotationMatrix(transform.rotation, rotation_matrix);
        const Vector3D rotated = {
            rotation_matrix[0] * translated.x + rotation_matrix[3] * translated.y + rotation_matrix[6] * translated.z,
            rotation_matrix[1] * translated.x + rotation_matrix[4] * translated.y + rotation_matrix[7] * translated.z,
            rotation_matrix[2] * translated.x + rotation_matrix[5] * translated.y + rotation_matrix[8] * translated.z,
        };

        return {
            (std::fabs(transform.scale.x) > 1e-8f) ? rotated.x / transform.scale.x : 0.0f,
            (std::fabs(transform.scale.y) > 1e-8f) ? rotated.y / transform.scale.y : 0.0f,
            (std::fabs(transform.scale.z) > 1e-8f) ? rotated.z / transform.scale.z : 0.0f,
        };
    }

    /** Matches display-plane viewport orientation (Euler XYZ + scale). */
    inline Vector3D TransformDisplayPlaneLocalToWorld(const Vector3D& local_pos, const Transform3D& transform)
    {
        Vector3D scaled = {
            local_pos.x * transform.scale.x,
            local_pos.y * transform.scale.y,
            local_pos.z * transform.scale.z,
        };

        Vector3D rotated = scaled;

        const float rx = transform.rotation.x * 3.14159265359f / 180.0f;
        const float ry = transform.rotation.y * 3.14159265359f / 180.0f;
        const float rz = transform.rotation.z * 3.14159265359f / 180.0f;

        float temp_y = rotated.y * std::cos(rx) - rotated.z * std::sin(rx);
        float temp_z = rotated.y * std::sin(rx) + rotated.z * std::cos(rx);
        rotated.y = temp_y;
        rotated.z = temp_z;

        float temp_x = rotated.x * std::cos(ry) + rotated.z * std::sin(ry);
        temp_z = -rotated.x * std::sin(ry) + rotated.z * std::cos(ry);
        rotated.x = temp_x;
        rotated.z = temp_z;

        temp_x = rotated.x * std::cos(rz) - rotated.y * std::sin(rz);
        temp_y = rotated.x * std::sin(rz) + rotated.y * std::cos(rz);
        rotated.x = temp_x;
        rotated.y = temp_y;

        return {
            rotated.x + transform.position.x,
            rotated.y + transform.position.y,
            rotated.z + transform.position.z,
        };
    }

    /** Inverse of TransformDisplayPlaneLocalToWorld (same Euler XYZ formulas, reverse order). */
    inline Vector3D TransformDisplayPlaneWorldToLocal(const Vector3D& world_pos, const Transform3D& transform)
    {
        Vector3D p{
            world_pos.x - transform.position.x,
            world_pos.y - transform.position.y,
            world_pos.z - transform.position.z,
        };

        const float deg = 3.14159265359f / 180.0f;
        const float rx = -transform.rotation.x * deg;
        const float ry = -transform.rotation.y * deg;
        const float rz = -transform.rotation.z * deg;

        float temp_x = p.x * std::cos(rz) - p.y * std::sin(rz);
        float temp_y = p.x * std::sin(rz) + p.y * std::cos(rz);
        p.x = temp_x;
        p.y = temp_y;

        temp_x = p.x * std::cos(ry) + p.z * std::sin(ry);
        float temp_z = -p.x * std::sin(ry) + p.z * std::cos(ry);
        p.x = temp_x;
        p.z = temp_z;

        temp_y = p.y * std::cos(rx) - p.z * std::sin(rx);
        temp_z = p.y * std::sin(rx) + p.z * std::cos(rx);
        p.y = temp_y;
        p.z = temp_z;

        const float inv_sx = (std::fabs(transform.scale.x) > 1e-8f) ? 1.0f / transform.scale.x : 1.0f;
        const float inv_sy = (std::fabs(transform.scale.y) > 1e-8f) ? 1.0f / transform.scale.y : 1.0f;
        const float inv_sz = (std::fabs(transform.scale.z) > 1e-8f) ? 1.0f / transform.scale.z : 1.0f;
        return {p.x * inv_sx, p.y * inv_sy, p.z * inv_sz};
    }

    /** Blocks along each side of the room for Output's Sampling: 2 at 0 %, 11 half way, 0 (none) at 100 %. */
    inline int SamplingBlocks(unsigned int resolution_pct)
    {
        return resolution_pct >= 100u ? 0 : (int)std::lround(2.0f * std::exp2(5.0f * resolution_pct / 100.0f));
    }

    /** To the middle of its block; what is outside 0..1 stays outside. */
    inline float BlockMiddle01(float t, int blocks)
    {
        float block = std::floor(t * blocks);
        if(t >= 0.0f && t <= 1.0f)
        {
            block = std::min(block, (float)(blocks - 1));
        }
        return (block + 0.5f) / blocks;
    }

}

#endif
