// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTSTRATUMBLEND_H
#define EFFECTSTRATUMBLEND_H

#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>

namespace EffectStratumBlend
{

inline const char* BandNameUi(int i)
{
    static const char* n[] = {"Floor", "Mid", "Ceiling"};
    return (i >= 0 && i < 3) ? n[i] : "?";
}

struct BandTuningPct
{
    std::array<int, 3> speed{{100, 100, 100}};
    std::array<int, 3> tight{{100, 100, 100}};
    std::array<int, 3> phase_deg{{0, 0, 0}};
    std::array<int, 3> motion_kind{{0, 0, 0}};
    std::array<int, 3> motion_rate{{100, 100, 100}};
};

struct BandBlendScalars
{
    float speed_mul = 1.0f;
    float tight_mul = 1.0f;
    float phase_deg = 0.0f;
};

/** What an author's shader gets: it knows one speed and one tightness, those of the middle band. The other
 *  two are for the colours (SpatialEffect3D::FillOverlayBands). */
inline BandBlendScalars MiddleBand(int layout_mode, const BandTuningPct& b)
{
    BandBlendScalars o;
    if(layout_mode == 1)
    {
        o.speed_mul = std::max(0.0f, (float)b.speed[1] * 0.01f);
        o.tight_mul = std::clamp((float)b.tight[1] * 0.01f, 0.25f, 4.0f);
        o.phase_deg = (float)b.phase_deg[1];
    }
    return o;
}

static inline void LoadJsonIntArray3Clamp(const nlohmann::json& settings,
                                   const char* key,
                                   std::array<int, 3>& out,
                                   int lo,
                                   int hi)
{
    if(!settings.contains(key) || !settings[key].is_array())
    {
        return;
    }
    const nlohmann::json& a = settings[key];
    for(size_t i = 0; i < 3 && i < a.size(); i++)
    {
        if(a[i].is_number_integer())
        {
            out[i] = std::clamp(a[i].get<int>(), lo, hi);
        }
    }
}

inline void LoadBandTuningJson(const nlohmann::json& settings, int& layout_mode, BandTuningPct& b)
{
    if(settings.contains("stratum_layout_mode") && settings["stratum_layout_mode"].is_number_integer())
    {
        layout_mode = std::clamp(settings["stratum_layout_mode"].get<int>(), 0, 1);
    }
    LoadJsonIntArray3Clamp(settings, "stratum_band_speed_pct", b.speed, 0, 200);
    LoadJsonIntArray3Clamp(settings, "stratum_band_tight_pct", b.tight, 25, 300);
    LoadJsonIntArray3Clamp(settings, "stratum_band_phase_deg", b.phase_deg, -180, 180);
    LoadJsonIntArray3Clamp(settings, "stratum_band_motion_kind", b.motion_kind, 0, 6);
    LoadJsonIntArray3Clamp(settings, "stratum_band_motion_rate", b.motion_rate, 0, 200);
}

inline void SaveBandTuningJson(nlohmann::json& j, int layout_mode, const BandTuningPct& b)
{
    j["stratum_layout_mode"] = layout_mode;
    j["stratum_band_speed_pct"] = nlohmann::json::array({b.speed[0], b.speed[1], b.speed[2]});
    j["stratum_band_tight_pct"] = nlohmann::json::array({b.tight[0], b.tight[1], b.tight[2]});
    j["stratum_band_phase_deg"] = nlohmann::json::array({b.phase_deg[0], b.phase_deg[1], b.phase_deg[2]});
    j["stratum_band_motion_kind"] = nlohmann::json::array({b.motion_kind[0], b.motion_kind[1], b.motion_kind[2]});
    j["stratum_band_motion_rate"] = nlohmann::json::array({b.motion_rate[0], b.motion_rate[1], b.motion_rate[2]});
}

}

#endif
