// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectListManager3D.h"

#include <algorithm>

EffectListManager3D* EffectListManager3D::get()
{
    static EffectListManager3D instance;
    return &instance;
}

void EffectListManager3D::RegisterEffect(EffectRegistration3D reg)
{
    if(!IsEffectRegistered(reg.class_name))
    {
        effect_order.push_back(reg.class_name);
    }
    const std::string class_name = reg.class_name;
    effects[class_name] = std::move(reg);
}

SpatialEffect3D* EffectListManager3D::CreateEffect(const std::string& class_name)
{
    const std::map<std::string, EffectRegistration3D>::iterator it = effects.find(class_name);
    if(it != effects.end())
    {
        return it->second.constructor();
    }
    return nullptr;
}

bool EffectListManager3D::IsEffectRegistered(const std::string& class_name) const
{
    if(class_name.empty())
    {
        return false;
    }
    return effects.find(class_name) != effects.end();
}

EffectRegistration3D EffectListManager3D::GetEffectInfo(const std::string& class_name) const
{
    const std::map<std::string, EffectRegistration3D>::const_iterator it = effects.find(class_name);
    if(it != effects.end())
    {
        return it->second;
    }
    return EffectRegistration3D();
}

std::map<std::string, std::vector<EffectRegistration3D>> EffectListManager3D::GetCategorizedEffects() const
{
    std::map<std::string, std::vector<EffectRegistration3D>> result;
    for(const std::string& name : effect_order)
    {
        const std::map<std::string, EffectRegistration3D>::const_iterator it = effects.find(name);
        if(it != effects.end())
        {
            result[it->second.category].push_back(it->second);
        }
    }
    for(std::pair<const std::string, std::vector<EffectRegistration3D>>& entry : result)
    {
        std::sort(entry.second.begin(), entry.second.end(),
                  [](const EffectRegistration3D& a, const EffectRegistration3D& b) {
                      return a.ui_name < b.ui_name;
                  });
    }
    return result;
}

std::vector<std::pair<std::string, std::string>> EffectListManager3D::GetRegisteredGames() const
{
    std::map<std::string, std::string> games;
    for(const std::string& name : effect_order)
    {
        const std::map<std::string, EffectRegistration3D>::const_iterator it = effects.find(name);
        if(it == effects.end())
        {
            continue;
        }
        const EffectRegistration3D& reg = it->second;
        if(reg.category != "Game" || reg.game_id.empty())
        {
            continue;
        }
        games[reg.game_id] = reg.game_label;
    }

    std::vector<std::pair<std::string, std::string>> result;
    result.reserve(games.size());
    for(const std::pair<const std::string, std::string>& git : games)
    {
        result.emplace_back(git.first, git.second);
    }
    std::sort(result.begin(), result.end(),
              [](const std::pair<std::string, std::string>& a,
                 const std::pair<std::string, std::string>& b) { return a.second < b.second; });
    return result;
}
