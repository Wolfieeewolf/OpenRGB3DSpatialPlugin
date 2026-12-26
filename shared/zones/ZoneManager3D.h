// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef ZONEMANAGER3D_H
#define ZONEMANAGER3D_H

#include "Zone3D.h"
#include <vector>
#include <string>
#include <nlohmann/json.hpp>

class ZoneManager3D
{
public:
    Zone3D* CreateZone(const std::string& name);
    void DeleteZone(int zone_idx);
    void ClearAllZones();
    void ControllerErased(int controller_idx);

    int GetZoneCount() const { return (int)zones.size(); }
    Zone3D* GetZone(int idx);
    Zone3D* GetZoneByName(const std::string& name) const;

    nlohmann::json ToJSON() const;
    void FromJSON(const nlohmann::json& json);

private:
    std::vector<std::unique_ptr<Zone3D>> zones;
};

#endif
