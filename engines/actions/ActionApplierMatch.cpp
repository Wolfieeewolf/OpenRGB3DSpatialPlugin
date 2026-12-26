// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionApplier.h"
#include "DeviceLedSender.h"
#include "ActionApplierDetail.h"
#include "VirtualController3D.h"
#include "ZoneManager3D.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace Action
{
namespace applier_detail
{

std::string ToLower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

bool PackIncludesController(const Pack& pack, RGBControllerInterface* c)
{
    if(!c)
    {
        return false;
    }
    if(pack.devices.empty())
    {
        return true;
    }
    for(const std::string& device : pack.devices)
    {
        if(ControllerMatchesDevice(c, device))
        {
            return true;
        }
    }
    return false;
}

/** By name, never by index: timeline rows often hold a shortened or "Zone N" label. */
static bool ZoneMatches(RGBControllerInterface* controller, unsigned int zone, const std::string& name)
{
    if(name.empty())
    {
        return true;
    }
    const auto alike = [&name](const std::string& other) { return NameMatches(other, name) || NameMatches(name, other); };
    if(zone < controller->GetZoneCount()
       && (alike(controller->GetZoneName(zone)) || alike(controller->GetZoneDisplayName(zone))))
    {
        return true;
    }
    /* "LEDs" is what the timeline calls the only strip of a device. */
    return alike("Zone " + std::to_string(zone)) || (name == "LEDs" && controller->GetZoneCount() <= 1);
}

std::vector<LEDPosition3D*> MatchingLeds(ControllerTransform* transform, const Target& target)
{
    std::vector<LEDPosition3D*> leds;
    leds.reserve(transform->led_positions.size());
    /* A zone's LEDs follow each other, and asking OpenRGB for a name takes the device's lock. */
    RGBControllerInterface* asked = nullptr;
    unsigned int asked_zone = 0;
    bool in_zone = false;
    for(LEDPosition3D& led : transform->led_positions)
    {
        RGBControllerInterface* const controller = led.controller ? led.controller : transform->controller;
        if(!controller)
        {
            continue;
        }
        if(target.kind == TargetKind::Zone)
        {
            if(controller != asked || led.zone_idx != asked_zone)
            {
                asked = controller;
                asked_zone = led.zone_idx;
                in_zone = ZoneMatches(controller, led.zone_idx, target.zone_name);
            }
            if(!in_zone)
            {
                continue;
            }
        }
        else if(target.kind == TargetKind::Leds)
        {
            unsigned int index = 0;
            if(!DeviceLedSender::GlobalLedIndex(controller, led.zone_idx, led.led_idx, &index)
               || std::find(target.led_indices.begin(), target.led_indices.end(), (int)index) == target.led_indices.end())
            {
                continue;
            }
        }
        leds.push_back(&led);
    }
    return leds;
}

} // namespace applier_detail

bool NameMatches(const std::string& haystack, const std::string& needle)
{
    if(needle.empty())
    {
        return true;
    }
    const std::string h = applier_detail::ToLower(haystack);
    const std::string n = applier_detail::ToLower(needle);
    return h.find(n) != std::string::npos;
}

bool TransformMatchesDevice(ControllerTransform* transform, const std::string& device_name)
{
    if(!transform)
    {
        return false;
    }
    if(device_name.empty())
    {
        return true;
    }
    if(transform->virtual_controller
       && NameMatches(transform->virtual_controller->GetName(), device_name))
    {
        return true;
    }
    if(transform->controller && ControllerMatchesDevice(transform->controller, device_name))
    {
        return true;
    }
    for(const LEDPosition3D& led : transform->led_positions)
    {
        if(led.controller && ControllerMatchesDevice(led.controller, device_name))
        {
            return true;
        }
    }
    return false;
}

bool TransformInSceneZone(int transform_index,
                          const Target& target,
                          ZoneManager3D* zone_manager)
{
    if(target.kind != TargetKind::SceneZone || !zone_manager || target.scene_zone_name.empty())
    {
        return false;
    }
    Zone3D* zone = zone_manager->GetZoneByName(target.scene_zone_name);
    return zone && zone->ContainsController(transform_index);
}

bool TrackAppliesToTransform(const Pack& pack,
                             const Track& track,
                             ControllerTransform* transform,
                             int transform_index,
                             ZoneManager3D* zone_manager)
{
    if(!transform || !PackIncludesTransform(pack, transform))
    {
        return false;
    }
    switch(track.target.kind)
    {
        case TargetKind::All:
            return true;
        case TargetKind::Device:
        case TargetKind::Zone:
        case TargetKind::Leds:
            return TransformMatchesDevice(transform, track.target.device_name);
        case TargetKind::SceneZone:
            return TransformInSceneZone(transform_index, track.target, zone_manager);
    }
    return false;
}

bool ControllerMatchesDevice(RGBControllerInterface* c, const std::string& device_name)
{
    if(!c)
    {
        return false;
    }
    if(device_name.empty())
    {
        return true;
    }
    return NameMatches(c->GetName(), device_name)
        || NameMatches(c->GetDisplayName(), device_name);
}

int FindZoneIndex(RGBControllerInterface* c, const std::string& zone_name)
{
    if(!c || zone_name.empty())
    {
        return -1;
    }
    const unsigned int zones = c->GetZoneCount();
    auto equals_ci = [](const std::string& a, const std::string& b) {
        return applier_detail::ToLower(a) == applier_detail::ToLower(b);
    };
    // Prefer exact name / display match so short substring hits cannot steal the wrong zone.
    for(unsigned int z = 0; z < zones; ++z)
    {
        if(equals_ci(c->GetZoneName(z), zone_name)
           || equals_ci(c->GetZoneDisplayName(z), zone_name))
        {
            return (int)z;
        }
    }
    for(unsigned int z = 0; z < zones; ++z)
    {
        if(NameMatches(c->GetZoneName(z), zone_name)
           || NameMatches(c->GetZoneDisplayName(z), zone_name)
           || NameMatches(zone_name, c->GetZoneName(z))
           || NameMatches(zone_name, c->GetZoneDisplayName(z)))
        {
            return (int)z;
        }
    }
    // Synthetic labels from the timeline ("Zone 0", …).
    if(zone_name.size() > 5)
    {
        const std::string lower = applier_detail::ToLower(zone_name);
        if(lower.rfind("zone ", 0) == 0)
        {
            try
            {
                const int idx = std::stoi(zone_name.substr(5));
                if(idx >= 0 && (unsigned int)idx < zones)
                {
                    return idx;
                }
            }
            catch(...)
            {
                /* "Zone x" with no number after it: not a numbered zone, match by name below. */
            }
        }
    }
    if(zone_name == "LEDs" && zones == 1)
    {
        return 0;
    }
    return -1;
}

bool PackIncludesTransform(const Pack& pack, ControllerTransform* transform)
{
    if(!transform)
    {
        return false;
    }
    if(pack.devices.empty())
    {
        return true;
    }
    for(const std::string& device : pack.devices)
    {
        if(TransformMatchesDevice(transform, device))
        {
            return true;
        }
    }
    return false;
}

} // namespace Action
