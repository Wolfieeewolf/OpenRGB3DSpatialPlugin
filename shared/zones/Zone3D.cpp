// SPDX-License-Identifier: GPL-2.0-or-later

#include "Zone3D.h"
#include "ListIndex.h"
#include <algorithm>

Zone3D::Zone3D(const std::string& name)
    : zone_name(name)
{
}

void Zone3D::AddController(int controller_idx)
{
    if(!ContainsController(controller_idx))
    {
        controller_indices.push_back(controller_idx);
    }
}

void Zone3D::ControllerErased(int controller_idx)
{
    EraseListIndex(controller_indices, controller_idx);
}

void Zone3D::ClearControllers()
{
    controller_indices.clear();
}

bool Zone3D::ContainsController(int controller_idx) const
{
    return std::find(controller_indices.begin(), controller_indices.end(), controller_idx)
           != controller_indices.end();
}

void Zone3D::SetControllers(std::vector<int> indices)
{
    controller_indices = std::move(indices);
}

nlohmann::json Zone3D::ToJSON() const
{
    nlohmann::json json;
    json["name"] = zone_name;
    json["controllers"] = controller_indices;
    return json;
}

std::unique_ptr<Zone3D> Zone3D::FromJSON(const nlohmann::json& json)
{
    std::unique_ptr<Zone3D> zone = std::make_unique<Zone3D>(json.value("name", "Unnamed Zone"));

    if(json.contains("controllers") && json["controllers"].is_array())
    {
        const nlohmann::json& controllers_array = json["controllers"];
        for(const nlohmann::json& controller_idx : controllers_array)
        {
            zone->AddController(controller_idx.get<int>());
        }
    }

    return zone;
}
