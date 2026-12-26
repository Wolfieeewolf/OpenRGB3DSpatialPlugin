// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectInstance3D.h"

bool EffectInstance3D::CreateEffect()
{
    effect.reset(EffectListManager3D::get()->CreateEffect(effect_class_name));
    if(!effect)
    {
        return false;
    }
    if(!saved_settings.empty())
    {
        effect->ApplySavedSettings(saved_settings);
    }
    effect->SetVolumeToolsUnlocked(volume_tools_unlocked);
    return true;
}

nlohmann::json EffectInstance3D::ToJson() const
{
    nlohmann::json j;

    j["name"] = name;
    j["zone_index"] = zone_index;
    j["blend_mode"] = (int)blend_mode;
    j["enabled"] = enabled;
    j["volume_tools_unlocked"] = volume_tools_unlocked;

    if(!effect_class_name.empty())
    {
        j["effect_type"] = effect_class_name;

        if(effect)
        {
            j["effect_settings"] = effect->SaveSettings();
        }
        else if(!saved_settings.is_null())
        {
            j["effect_settings"] = saved_settings;
        }
    }

    return j;
}

std::unique_ptr<EffectInstance3D> EffectInstance3D::FromJson(const nlohmann::json& j)
{
    std::unique_ptr<EffectInstance3D> instance = std::make_unique<EffectInstance3D>();

    if(j.contains("name") && j["name"].is_string())
    {
        instance->name = j["name"].get<std::string>();
    }

    if(j.contains("zone_index") && j["zone_index"].is_number_integer())
    {
        instance->zone_index = j["zone_index"].get<int>();
    }

    if(j.contains("blend_mode") && j["blend_mode"].is_number_integer())
    {
        int bm = j["blend_mode"].get<int>();
        if(bm >= (int)BlendMode::NO_BLEND && bm <= (int)BlendMode::MIN)
        {
            instance->blend_mode = (BlendMode)bm;
        }
    }

    if(j.contains("enabled") && j["enabled"].is_boolean())
    {
        instance->enabled = j["enabled"].get<bool>();
    }

    if(j.contains("volume_tools_unlocked") && j["volume_tools_unlocked"].is_boolean())
    {
        instance->volume_tools_unlocked = j["volume_tools_unlocked"].get<bool>();
    }

    if(j.contains("effect_type") && j["effect_type"].is_string())
    {
        instance->effect_class_name = j["effect_type"].get<std::string>();
        if(j.contains("effect_settings"))
        {
            instance->saved_settings = j["effect_settings"];
        }
    }

    return instance;
}
