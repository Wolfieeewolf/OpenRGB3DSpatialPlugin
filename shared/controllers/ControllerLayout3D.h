// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef CONTROLLERLAYOUT3D_H
#define CONTROLLERLAYOUT3D_H

#include <vector>
#include "RGBController.h"
#include "LEDPosition3D.h"
#include "MatrixWiringOrder.h"

struct ControllerTransform;

class ControllerLayout3D
{
public:
    static std::vector<LEDPosition3D> GenerateCustomGridLayout(RGBControllerInterface* controller,
                                                              int columns,
                                                              bool center_layout = true,
                                                              MatrixWiringOrder linear_order = MatrixWiringOrder::HorizontalTopLeftZigzag,
                                                              bool use_openrgb_matrix_maps = true);
    /** A real device as it goes into the room: a strip breaks into rows of kDeviceColumns lights. */
    static constexpr int kDeviceColumns = 10;
    static std::vector<LEDPosition3D> GenerateCustomGridLayoutWithSpacing(RGBControllerInterface* controller,
                                                                          float spacing_mm_x,
                                                                          float spacing_mm_y,
                                                                          float spacing_mm_z,
                                                                          float grid_scale_mm);
    static Vector3D GetControllerCenterWorld(const ControllerTransform* ctrl_transform);
    /** LED AABB center in local layout space — same pivot UpdateWorldPositions / effects use. */
    static Vector3D GetLedLocalCenter(const ControllerTransform* ctrl_transform);
    static void UpdateWorldPositions(ControllerTransform* ctrl_transform);
    /** UpdateWorldPositions only when needed: the dirty flag is set, or the transform or LED
     *  count changed since the last update. Per-frame paths call this. */
    static void EnsureWorldPositions(ControllerTransform* ctrl_transform);
    /** Goes up every time any device's LED positions are recomputed. Caches of data built from
     *  LED positions (with a device-list fingerprint) rebuild only when it moves. */
    static unsigned int LayoutRevision();
    static void MarkWorldPositionsDirty(ControllerTransform* ctrl_transform);
    static void CalculateControllerLocalBounds(const ControllerTransform* ctrl_transform,
                                               Vector3D& min_bounds,
                                               Vector3D& max_bounds);

    /** Viewport-only: build evenly spaced draw samples along the mapped strip polyline (shared colour per section). */
    struct ViewportStripDrawSample
    {
        Vector3D position;
        size_t   logical_index;
    };

    static void BuildViewportStripDrawSamples(const ControllerTransform* ctrl_transform,
                                              std::vector<ViewportStripDrawSample>& out_samples);
};

#endif
