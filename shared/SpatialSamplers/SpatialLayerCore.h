// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIALLAYERCORE_H
#define SPATIALLAYERCORE_H

#include <algorithm>
#include <array>
#include <cmath>

namespace SpatialLayerCore
{

/** Height bands: floor, middle, top. */
constexpr int kLayerCount = 3;

struct Basis
{
    float forward_x = 0.0f;
    float forward_y = 0.0f;
    float forward_z = 1.0f;
    float up_x = 0.0f;
    float up_y = 1.0f;
    float up_z = 0.0f;
    bool valid = false;
};

struct SamplePoint
{
    float grid_x = 0.0f;
    float grid_y = 0.0f;
    float grid_z = 0.0f;
    float origin_x = 0.0f;
    float origin_y = 0.0f;
    float origin_z = 0.0f;
    float y_norm = 0.5f;
};

struct MapperSettings
{
    float directional_sharpness = 1.6f;
    float center_size = 0.14f;
    float blend_softness = 0.10f;
    float floor_end = 0.30f;
    float upper_end = 0.78f;
    float compass_azimuth_offset_rad = 0.0f;
    /** When true: one sector and one height band per sample (amBX-style), no neighbor or layer blend. */
    bool discrete_compass_zones = false;
};

struct CompassStratumSample
{
    int sector_i0 = 0;
    int sector_i1 = 0;
    float sector_t = 0.0f;
    float directional_blend = 1.0f;
    float layer_w[kLayerCount]{};
    bool valid = false;
    bool discrete = false;
};

void ComputeVerticalStratumWeights(float y_norm, const MapperSettings& settings, float (&out_w)[kLayerCount]);

void MakeBasisFromEffectEulerDegrees(float yaw_deg, float pitch_deg, float roll_deg, Basis& out);

bool MapPositionToCompassStrata(const Basis& basis,
                                const SamplePoint& sample,
                                const MapperSettings& settings,
                                CompassStratumSample& out);

inline void InitAudioEffectMapperSettings(MapperSettings& m, float normalized_scale_01, float scaled_detail)
{
    const float d = std::clamp(scaled_detail, 0.05f, 1.0f);
    const float s = std::clamp(normalized_scale_01, 0.05f, 1.0f);
    m.floor_end = 0.30f;
    m.upper_end = 0.78f;
    m.blend_softness = std::clamp(0.09f + 0.06f * (1.0f - d), 0.05f, 0.22f);
    m.center_size = std::clamp(0.10f + 0.22f * s, 0.06f, 0.52f);
    m.directional_sharpness = std::clamp(0.95f + d * 0.12f, 0.85f, 2.3f);
}

float CompassStratumHueOffsetDegrees(const Basis& basis,
                                     const SamplePoint& sample,
                                     const MapperSettings& settings);

float CompassStratumPalettePosition01(const CompassStratumSample& css,
                                      const int layer_spin_sign[kLayerCount],
                                      float time_scroll,
                                      float plane_mix01,
                                      float plane_angle01);

inline float ShiftGradient01WithCompassHue(float pos01, float compass_hue_deg)
{
    float p = std::fmod(pos01 + compass_hue_deg / 360.0f, 1.0f);
    if(p < 0.0f)
    {
        p += 1.0f;
    }
    return p;
}

}

#endif
