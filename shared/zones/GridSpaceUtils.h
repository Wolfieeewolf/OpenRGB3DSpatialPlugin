// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GRIDSPACEUTILS_H
#define GRIDSPACEUTILS_H

#include <memory>
#include <vector>

#include "LEDPosition3D.h"

/** Default mm per grid unit when layout scale is unset or invalid. */
constexpr float DEFAULT_GRID_SCALE_MM = 10.0f;

/** One side of the room when it has no size yet. */
constexpr float DEFAULT_ROOM_SIZE_MM = 1000.0f;

/** Returns a positive grid scale; substitutes DEFAULT_GRID_SCALE_MM when invalid. */
float SafeGridScaleMm(float grid_scale_mm);

float MMToGridUnits(float mm, float grid_scale_mm);
float GridUnitsToMM(float units, float grid_scale_mm);

/** The middle of the mapped controllers, each counted once however many lights it has: what the Spatial
 *  Anchor "Mapped lights" radiates from. False when there are no lights. */
bool TryComputeLedCentroid(const std::vector<std::unique_ptr<ControllerTransform>>& transforms, Vector3D* out_centroid);

#endif
