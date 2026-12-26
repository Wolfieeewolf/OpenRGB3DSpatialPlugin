// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "OpenRGBPluginInterface.h"
#include "ControllerLayout3D.h"
#include "RGBController/RGBController.h"

#include <memory>
#include <vector>

/** Whether OpenRGB still has this device: a pointer kept while a window was open may be to a deleted one. */
bool IsConnected(OpenRGBPluginAPIInterface* api, const RGBControllerInterface* controller);

bool TryGetObjectCreatorGlobalLedIndex(RGBControllerInterface* controller,
                                      unsigned int zone_idx,
                                      unsigned int led_idx,
                                      unsigned int* global_led_idx);

/** Real assignable LED (not KEY_EN_UNUSED / empty-name keyboard matrix filler). */
bool IsAssignableControllerLed(RGBControllerInterface* controller, unsigned int global_led_idx);

bool TryGetCanonicalPhysicalSpacing(const std::vector<std::unique_ptr<ControllerTransform>>& transforms,
                                    RGBControllerInterface* controller,
                                    float& out_x,
                                    float& out_y,
                                    float& out_z);
