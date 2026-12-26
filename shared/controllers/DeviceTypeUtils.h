// SPDX-License-Identifier: GPL-2.0-or-later
//
// device_type -> display name, from OpenRGB itself (plugin API DeviceTypeToString), so the
// plugin always shows the same names OpenRGB does, including types added in later versions.

#pragma once

#include "PluginLog.h"

#include <string>

inline std::string PluginDeviceTypeToString(device_type type)
{
    return g_3dspatial_plugin_api ? g_3dspatial_plugin_api->DeviceTypeToString(type) : std::string("Unknown");
}
