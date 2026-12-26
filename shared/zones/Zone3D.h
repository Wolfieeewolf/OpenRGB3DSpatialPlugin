// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef ZONE3D_H
#define ZONE3D_H

#include <memory>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

class Zone3D
{
public:
    explicit Zone3D(const std::string& name);

    void AddController(int controller_idx);
    void ClearControllers();
    /** A device left the scene: the ones after it moved up. */
    void ControllerErased(int controller_idx);
    bool ContainsController(int controller_idx) const;
    /** Replace membership order (used by Actions timeline drag-reorder). */
    void SetControllers(std::vector<int> indices);

    std::string GetName() const { return zone_name; }
    const std::vector<int>& GetControllers() const { return controller_indices; }
    int GetControllerCount() const { return (int)controller_indices.size(); }

    nlohmann::json ToJSON() const;
    static std::unique_ptr<Zone3D> FromJSON(const nlohmann::json& json);

private:
    std::string zone_name;
    std::vector<int> controller_indices;
};

#endif
