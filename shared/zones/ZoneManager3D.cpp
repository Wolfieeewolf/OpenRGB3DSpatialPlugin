// SPDX-License-Identifier: GPL-2.0-or-later

#include "ZoneManager3D.h"
#include "PluginLog.h"

Zone3D* ZoneManager3D::CreateZone(const std::string& name)
{
    zones.push_back(std::make_unique<Zone3D>(name));
    return zones.back().get();
}

void ZoneManager3D::DeleteZone(int zone_idx)
{
    if(zone_idx >= 0 && zone_idx < (int)zones.size())
    {
        zones.erase(zones.begin() + zone_idx);
    }
}

void ZoneManager3D::ControllerErased(int controller_idx)
{
    for(const std::unique_ptr<Zone3D>& zone : zones)
    {
        zone->ControllerErased(controller_idx);
    }
}

void ZoneManager3D::ClearAllZones()
{
    zones.clear();
}

Zone3D* ZoneManager3D::GetZone(int idx)
{
    if(idx >= 0 && idx < (int)zones.size())
    {
        return zones[idx].get();
    }
    return nullptr;
}

Zone3D* ZoneManager3D::GetZoneByName(const std::string& name) const
{
    for(const std::unique_ptr<Zone3D>& zone : zones)
    {
        if(zone->GetName() == name)
        {
            return zone.get();
        }
    }
    return nullptr;
}

nlohmann::json ZoneManager3D::ToJSON() const
{
    nlohmann::json json;
    nlohmann::json zones_array = nlohmann::json::array();

    for(const std::unique_ptr<Zone3D>& zone : zones)
    {
        zones_array.push_back(zone->ToJSON());
    }

    json["zones"] = zones_array;
    return json;
}

void ZoneManager3D::FromJSON(const nlohmann::json& json)
{
    ClearAllZones();

    if(json.contains("zones") && json["zones"].is_array())
    {
        const nlohmann::json& zones_array = json["zones"];
        for(size_t i = 0; i < zones_array.size(); i++)
        {
            try
            {
                zones.push_back(Zone3D::FromJSON(zones_array[i]));
            }
            catch(const std::exception& e)
            {
                LOG_WARNING("[OpenRGB3DSpatialPlugin] Skipping invalid zone in layout JSON: %s", e.what());
            }
        }
    }
}
