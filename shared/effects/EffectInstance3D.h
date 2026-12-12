// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTINSTANCE3D_H
#define EFFECTINSTANCE3D_H

#include <string>
#include <memory>
#include "SpatialEffect3D.h"
#include "RGBController.h"
#include "EffectListManager3D.h"
#include <nlohmann/json.hpp>

enum class BlendMode
{
    NO_BLEND,
    REPLACE,
    ADD,
    MULTIPLY,
    SCREEN,
    MAX,
    MIN
};

inline const char* BlendModeToString(BlendMode mode)
{
    switch(mode)
    {
        case BlendMode::NO_BLEND:  return "No Blend";
        case BlendMode::REPLACE:   return "Replace";
        case BlendMode::ADD:       return "Add";
        case BlendMode::MULTIPLY:  return "Multiply";
        case BlendMode::SCREEN:    return "Screen";
        case BlendMode::MAX:       return "Max";
        case BlendMode::MIN:       return "Min";
        default:                   return "Unknown";
    }
}

struct EffectInstance3D
{
    std::string name;
    std::string effect_class_name;
    std::unique_ptr<SpatialEffect3D> effect;
    int zone_index;
    BlendMode blend_mode;
    bool enabled;
    /**
     * Volume tools (gizmo place/rotate/scale/skew, volume shape) are always part of
     * the layer model; when false they stay locked for the standard fill-grid feel.
     */
    bool volume_tools_unlocked;
    int id;
    std::unique_ptr<nlohmann::json> saved_settings;

    EffectInstance3D()
        : name("New Effect")
        , effect_class_name("")
        , effect(nullptr)
        , zone_index(-1)
        , blend_mode(BlendMode::NO_BLEND)
        , enabled(true)
        , volume_tools_unlocked(false)
        , id(0)
        , saved_settings(nullptr)
    {
    }

    unsigned int GetEffectiveTargetFPS() const
    {
        return (effect && enabled) ? effect->GetTargetFPS() : 0;
    }

    std::string GetDisplayName() const
    {
        std::string zone_name = (zone_index == -1) ? "All" : "Zone " + std::to_string(zone_index);
        return GetEffectTypeName() + " - " + zone_name + " - " + BlendModeToString(blend_mode);
    }

    /** Short name for the layer row and card: the effect, plus the zone when it isn't all of them
        (the blend has its own badge). */
    std::string GetLayerName() const
    {
        return zone_index == -1 ? GetEffectTypeName()
                                : GetEffectTypeName() + " (zone " + std::to_string(zone_index) + ")";
    }

    std::string GetEffectTypeName() const
    {
        std::string effect_type;
        if(effect)
        {
            effect_type = effect->GetEffectInfo().effect_name;
        }
        else if(!name.empty() && name != "New Effect")
        {
            effect_type = name;
        }
        else if(!effect_class_name.empty())
        {
            EffectRegistration3D info = EffectListManager3D::get()->GetEffectInfo(effect_class_name);
            effect_type = info.ui_name.empty() ? effect_class_name : info.ui_name;
        }
        else
        {
            effect_type = "None";
        }

        return effect_type;
    }

    nlohmann::json ToJson() const;
    static std::unique_ptr<EffectInstance3D> FromJson(const nlohmann::json& j);
};

inline RGBColor BlendColors(RGBColor base, RGBColor overlay, BlendMode mode)
{
    unsigned char base_r = RGBGetRValue(base);
    unsigned char base_g = RGBGetGValue(base);
    unsigned char base_b = RGBGetBValue(base);

    unsigned char overlay_r = RGBGetRValue(overlay);
    unsigned char overlay_g = RGBGetGValue(overlay);
    unsigned char overlay_b = RGBGetBValue(overlay);

    unsigned char result_r, result_g, result_b;

    switch(mode)
    {
        case BlendMode::NO_BLEND:
            return overlay;

        case BlendMode::REPLACE:
            return overlay;

        case BlendMode::ADD:
            result_r = (unsigned char)std::min(255, (int)base_r + (int)overlay_r);
            result_g = (unsigned char)std::min(255, (int)base_g + (int)overlay_g);
            result_b = (unsigned char)std::min(255, (int)base_b + (int)overlay_b);
            break;

        case BlendMode::MULTIPLY:
            result_r = (unsigned char)((base_r * overlay_r) / 255);
            result_g = (unsigned char)((base_g * overlay_g) / 255);
            result_b = (unsigned char)((base_b * overlay_b) / 255);
            break;

        case BlendMode::SCREEN:
            result_r = (unsigned char)(255 - ((255 - base_r) * (255 - overlay_r)) / 255);
            result_g = (unsigned char)(255 - ((255 - base_g) * (255 - overlay_g)) / 255);
            result_b = (unsigned char)(255 - ((255 - base_b) * (255 - overlay_b)) / 255);
            break;

        case BlendMode::MAX:
            result_r = std::max(base_r, overlay_r);
            result_g = std::max(base_g, overlay_g);
            result_b = std::max(base_b, overlay_b);
            break;

        case BlendMode::MIN:
            result_r = std::min(base_r, overlay_r);
            result_g = std::min(base_g, overlay_g);
            result_b = std::min(base_b, overlay_b);
            break;

        default:
            return base;
    }

    return ToRGBColor(result_r, result_g, result_b);
}

#endif // EFFECTINSTANCE3D_H
