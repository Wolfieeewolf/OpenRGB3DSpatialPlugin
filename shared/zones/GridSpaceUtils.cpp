// SPDX-License-Identifier: GPL-2.0-or-later

#include "GridSpaceUtils.h"

#include "ControllerLayout3D.h"

float SafeGridScaleMm(float grid_scale_mm)
{
    return (grid_scale_mm > 0.001f) ? grid_scale_mm : DEFAULT_GRID_SCALE_MM;
}

float MMToGridUnits(float mm, float grid_scale_mm)
{
    return mm / SafeGridScaleMm(grid_scale_mm);
}

float GridUnitsToMM(float units, float grid_scale_mm)
{
    return units * SafeGridScaleMm(grid_scale_mm);
}

bool TryComputeLedCentroid(const std::vector<std::unique_ptr<ControllerTransform>>& transforms, Vector3D* out_centroid)
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    int controllers = 0;
    for(const std::unique_ptr<ControllerTransform>& transform : transforms)
    {
        if(!transform || transform->hidden_by_virtual || transform->led_positions.empty())
        {
            continue;
        }
        ControllerLayout3D::EnsureWorldPositions(transform.get());
        const double share = 1.0 / (double)transform->led_positions.size();
        for(const LEDPosition3D& led : transform->led_positions)
        {
            x += led.world_position.x * share;
            y += led.world_position.y * share;
            z += led.world_position.z * share;
        }
        ++controllers;
    }
    if(controllers == 0)
    {
        return false;
    }
    *out_centroid = {(float)(x / controllers), (float)(y / controllers), (float)(z / controllers)};
    return true;
}
