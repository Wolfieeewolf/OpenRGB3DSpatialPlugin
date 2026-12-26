// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QString>
#include <string>

#include "RGBController/RGBController.h"

struct ControllerTransform;

namespace ControllerDisplay
{
QString FromStd(const std::string& text);
bool  IsGenericDeviceName(const QString& name, device_type type);

/** Device name for UI lists; uses OpenRGB GetName(), with description/vendor only when the name is generic. */
QString FormatRgbControllerTitle(RGBControllerInterface* controller);

/** A device placed in the scene: "Name", "Name - Zone", "Name - LED" or "[Custom] Name". */
QString PlacedDeviceName(const ControllerTransform& device);
/** The same with "[Device] ", "[Zone] " or "[LED] " in front: a row of the scene list. */
QString PlacedDeviceEntry(const ControllerTransform& device);
}
