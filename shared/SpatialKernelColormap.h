// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALKERNELCOLORMAP_H
#define SPATIALKERNELCOLORMAP_H

#include "StripPatternSurface.h"
#include "SpatialPatternKernels/SpatialPatternKernels.h"
#include "SpatialPatternKernels/SpatialPatternPalettes.h"
#include "SpatialEffect3D.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>

inline RGBColor ResolveStripKernelFinalColor(int kernel_id, float palette01, float time_sec)
{
    float p = std::fmod(palette01, 1.0f);
    if(p < 0.0f)
    {
        p += 1.0f;
    }
    kernel_id = SpatialPatternKernelClamp(kernel_id);
    return SampleKernelPatternPalette(kernel_id, p, time_sec);
}

/** Freq/detail scaling for strip-colormap prepare. */
inline void StripColormapClockScale(float freq_norm,
                                    float detail_norm,
                                    float kernel_rep,
                                    float phase01,
                                    float time_sec,
                                    float& phase_eff,
                                    float& time_eff,
                                    float& kernel_rep_eff)
{
    kernel_rep_eff = std::max(1.0f, kernel_rep * (0.65f + 0.70f * detail_norm));
    phase_eff = phase01 * (0.70f + 0.55f * freq_norm);
    time_eff = time_sec * (0.55f + 0.90f * freq_norm);
}

inline void StripColormapSaveCanonical(nlohmann::json& j,
                                      bool on,
                                      int kern,
                                      float rep,
                                      int unfold,
                                      float dir,
                                      int color_from = 0)
{
    j["strip_cmap_on"] = on;
    kern = SpatialPatternKernelClamp(kern);
    const char* kernel_id = SpatialPatternKernelId(kern);
    if(kernel_id && kernel_id[0] != '\0')
    {
        j["strip_cmap_kernel"] = kernel_id;
    }
    else
    {
        j["strip_cmap_kernel"] = kern;
    }
    j["strip_cmap_rep"] = rep;
    j["strip_cmap_unfold"] = unfold;
    j["strip_cmap_dir"] = dir;
    j["strip_cmap_color_from"] = std::clamp(color_from, 0, 1);
}

inline void StripColormapLoadCanonical(const nlohmann::json& settings,
                                       bool& on,
                                       int& kern,
                                       float& rep,
                                       int& unfold,
                                       float& dir,
                                       int& color_from)
{
    if(settings.contains("strip_cmap_on") && settings["strip_cmap_on"].is_boolean())
    {
        on = settings["strip_cmap_on"].get<bool>();
    }
    if(settings.contains("strip_cmap_kernel"))
    {
        const nlohmann::json& k = settings["strip_cmap_kernel"];
        if(k.is_string())
        {
            const int found = SpatialPatternKernelFindById(k.get<std::string>());
            if(found >= 0)
            {
                kern = found;
            }
        }
    }
    if(settings.contains("strip_cmap_rep") && settings["strip_cmap_rep"].is_number())
    {
        rep = std::max(1.0f, std::min(40.0f, settings["strip_cmap_rep"].get<float>()));
    }
    if(settings.contains("strip_cmap_unfold") && settings["strip_cmap_unfold"].is_number_integer())
    {
        unfold = std::clamp(settings["strip_cmap_unfold"].get<int>(), 0, (int)StripPatternSurface::UnfoldMode::COUNT - 1);
    }
    if(settings.contains("strip_cmap_dir") && settings["strip_cmap_dir"].is_number())
    {
        dir = std::fmod(settings["strip_cmap_dir"].get<float>() + 360.0f, 360.0f);
    }
    if(settings.contains("strip_cmap_color_from") && settings["strip_cmap_color_from"].is_number_integer())
    {
        color_from = std::clamp(settings["strip_cmap_color_from"].get<int>(), 0, 1);
    }
}

#endif
