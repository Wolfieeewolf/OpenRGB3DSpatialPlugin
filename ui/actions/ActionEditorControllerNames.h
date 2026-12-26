// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "ActionApplier.h"
#include "LEDPosition3D.h"
#include "VirtualController3D.h"

#include <string>

/** What packs call a scene controller. */
inline std::string ControllerKeyName(const ControllerTransform& device)
{
    if(device.virtual_controller)
    {
        return device.virtual_controller->GetName();
    }
    if(device.IsWaiting())
    {
        return device.saved_display_name.empty() ? device.saved_name : device.saved_display_name;
    }
    const std::string display = device.controller->GetDisplayName();
    return display.empty() ? device.controller->GetName() : display;
}

/** Packs name controllers loosely: "Keychron" finds "Keychron Q6". */
inline bool ControllerNamesMatch(const std::string& a, const std::string& b)
{
    return Action::NameMatches(a, b) || Action::NameMatches(b, a);
}
