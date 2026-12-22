// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialLayerCore.h"
#include "SpatialBasisUtils.h"

#include <algorithm>
#include <cmath>

namespace SpatialLayerCore
{
namespace detail
{
constexpr float kTwoPi = 6.28318530717958647692f;

static inline float Clamp01(float x)
{
    return std::clamp(x, 0.0f, 1.0f);
}

static float RampWeight(float x, float lo, float hi, float softness)
{
    if(hi <= lo + 1e-6f)
    {
        return 0.0f;
    }
    const float s = std::max(1e-4f, softness);
    if(x <= lo - s || x >= hi + s)
    {
        return 0.0f;
    }
    if(x >= lo + s && x <= hi - s)
    {
        return 1.0f;
    }
    if(x < lo + s)
    {
        return Clamp01((x - (lo - s)) / (2.0f * s));
    }
    return Clamp01(((hi + s) - x) / (2.0f * s));
}

static void ComputeLayerWeights(float y_norm, const MapperSettings& settings, float (&out_w)[kLayerCount])
{
    const float y = Clamp01(y_norm);
    const float soft = std::clamp(settings.blend_softness, 0.02f, 0.35f);
    const float b0 = std::clamp(settings.floor_end, 0.08f, 0.55f);

    const float b1 = std::clamp(std::max(b0 + 0.08f, settings.upper_end), b0 + 0.08f, 0.92f);
    out_w[0] = RampWeight(y, 0.0f, b0, soft);
    out_w[1] = RampWeight(y, b0, b1, soft);
    out_w[2] = RampWeight(y, b1, 1.0f, soft);

    const float sum = out_w[0] + out_w[1] + out_w[2];
    if(sum <= 1e-5f)
    {
        out_w[1] = 1.0f;
        return;
    }
    const float inv = 1.0f / sum;
    for(int i = 0; i < kLayerCount; i++)
    {
        out_w[i] *= inv;
    }
}

static bool ComputeLocalDir(const Basis& basis, const SamplePoint& sample, float& out_lx, float& out_ly, float& out_lz)
{
    SpatialBasisUtils::BasisVectors b = SpatialBasisUtils::BuildOrthonormalBasis(basis.forward_x,
                                                                                  basis.forward_y,
                                                                                  basis.forward_z,
                                                                                  basis.up_x,
                                                                                  basis.up_y,
                                                                                  basis.up_z);

    float ox = sample.grid_x - sample.origin_x;
    float oy = sample.grid_y - sample.origin_y;
    float oz = sample.grid_z - sample.origin_z;
    if(!SpatialBasisUtils::NormalizeDirection(ox, oy, oz, ox, oy, oz))
    {
        return false;
    }
    SpatialBasisUtils::ToLocal(b, ox, oy, oz, out_lx, out_ly, out_lz);
    return true;
}

static void RotateDirectionEuler(float x,
                                 float y,
                                 float z,
                                 float yaw_deg,
                                 float pitch_deg,
                                 float roll_deg,
                                 float& ox,
                                 float& oy,
                                 float& oz)
{
    const float k = 3.14159265359f / 180.0f;
    const float yaw = yaw_deg * k;
    float nx = x * cosf(yaw) - z * sinf(yaw);
    float nz = x * sinf(yaw) + z * cosf(yaw);
    float ny = y;

    const float pitch = pitch_deg * k;
    float py = ny * cosf(pitch) - nz * sinf(pitch);
    float pz = ny * sinf(pitch) + nz * cosf(pitch);
    float px = nx;

    const float roll = roll_deg * k;
    ox = px * cosf(roll) - py * sinf(roll);
    oy = px * sinf(roll) + py * cosf(roll);
    oz = pz;
}

}

void ComputeVerticalStratumWeights(float y_norm, const MapperSettings& settings, float (&out_w)[kLayerCount])
{
    detail::ComputeLayerWeights(y_norm, settings, out_w);
}

void MakeBasisFromEffectEulerDegrees(float yaw_deg, float pitch_deg, float roll_deg, Basis& out)
{
    detail::RotateDirectionEuler(0.0f, 0.0f, 1.0f, yaw_deg, pitch_deg, roll_deg, out.forward_x, out.forward_y, out.forward_z);
    detail::RotateDirectionEuler(0.0f, 1.0f, 0.0f, yaw_deg, pitch_deg, roll_deg, out.up_x, out.up_y, out.up_z);
    out.valid = true;
}

bool MapPositionToCompassStrata(const Basis& basis,
                                const SamplePoint& sample,
                                const MapperSettings& settings,
                                CompassStratumSample& out)
{
    out = CompassStratumSample{};
    if(!basis.valid)
    {
        return false;
    }

    float lx = 0.0f;
    float ly = 0.0f;
    float lz = 1.0f;
    if(!detail::ComputeLocalDir(basis, sample, lx, ly, lz))
    {
        return false;
    }

    const float az = std::atan2(lx, lz) + settings.compass_azimuth_offset_rad;
    float pos = az * (8.0f / detail::kTwoPi);
    if(pos < 0.0f)
    {
        pos += 8.0f;
    }

    const float horiz = std::sqrt(std::max(0.0f, lx * lx + lz * lz));
    const float center_size = std::clamp(settings.center_size, 0.02f, 0.65f);
    const float center_soft = std::max(0.01f, std::clamp(settings.blend_softness, 0.02f, 0.35f) * 0.75f);
    const float center_w = detail::Clamp01((center_size + center_soft - horiz) / (2.0f * center_soft));

    if(settings.discrete_compass_zones)
    {
        int sector = ((int)std::lround(pos)) & 7;
        if(sector < 0)
        {
            sector = 0;
        }
        if(sector > 7)
        {
            sector &= 7;
        }
        out.sector_i0 = sector;
        out.sector_i1 = sector;
        out.sector_t = 0.0f;
        out.directional_blend = (center_w > 0.5f) ? 0.0f : 1.0f;
        detail::ComputeLayerWeights(sample.y_norm, settings, out.layer_w);
        int dominant = 0;
        float best_w = out.layer_w[0];
        for(int i = 1; i < kLayerCount; i++)
        {
            if(out.layer_w[i] > best_w)
            {
                best_w = out.layer_w[i];
                dominant = i;
            }
        }
        for(int i = 0; i < kLayerCount; i++)
        {
            out.layer_w[i] = (i == dominant) ? 1.0f : 0.0f;
        }
        out.discrete = true;
        out.valid = true;
        return true;
    }

    out.sector_i0 = ((int)std::floor(pos)) & 7;
    out.sector_i1 = (out.sector_i0 + 1) & 7;
    const float t = pos - std::floor(pos);
    const float sharp = std::max(0.8f, settings.directional_sharpness);
    float sector_t = t;
    if(sharp > 1.001f)
    {
        const float p0 = std::pow(1.0f - t, sharp);
        const float p1 = std::pow(t, sharp);
        const float s = p0 + p1;
        if(s > 1e-6f)
        {
            sector_t = p1 / s;
        }
    }
    out.sector_t = sector_t;
    out.directional_blend = 1.0f - center_w;

    detail::ComputeLayerWeights(sample.y_norm, settings, out.layer_w);
    out.valid = true;
    return true;
}

float CompassStratumPalettePosition01(const CompassStratumSample& css,
                                      const int layer_spin_sign[kLayerCount],
                                      float time_scroll,
                                      float plane_mix01,
                                      float plane_angle01)
{
    if(!css.valid || !layer_spin_sign)
    {
        return std::clamp(plane_angle01, 0.0f, 1.0f);
    }
    float sector_mixed = 0.5f;
    if(css.discrete)
    {
        if(css.directional_blend < 0.5f)
        {
            sector_mixed = 0.5f;
        }
        else
        {
            sector_mixed = (float)css.sector_i0 * (1.0f / 8.0f);
        }
    }
    else
    {
        const float sector01 = ((float)css.sector_i0 + css.sector_t) * (1.0f / 8.0f);
        sector_mixed = css.directional_blend * sector01 + (1.0f - css.directional_blend) * 0.5f;
    }
    float spin_w = 0.0f;
    for(int i = 0; i < kLayerCount; i++)
    {
        spin_w += css.layer_w[i] * (float)layer_spin_sign[i];
    }
    const float scroll = spin_w * time_scroll;
    const float pm = std::clamp(plane_mix01, 0.0f, 1.0f);
    const float pa = std::clamp(plane_angle01, 0.0f, 1.0f);
    const float local = pm * (pa - 0.5f);
    float p = sector_mixed + scroll + local;
    p = std::fmod(p, 1.0f);
    if(p < 0.0f)
    {
        p += 1.0f;
    }
    return p;
}

float CompassStratumHueOffsetDegrees(const Basis& basis,
                                     const SamplePoint& sample,
                                     const MapperSettings& settings)
{
    CompassStratumSample css{};
    if(!MapPositionToCompassStrata(basis, sample, settings, css) || !css.valid)
    {
        return 0.0f;
    }
    float h = 0.0f;
    if(css.discrete)
    {
        if(css.directional_blend < 0.5f)
        {
            h = 8.0f * 16.0f;
        }
        else
        {
            h = (float)css.sector_i0 * 16.0f;
        }
    }
    else
    {
        h = css.directional_blend * ((float)css.sector_i0 * 16.0f + css.sector_t * 16.0f);
    }
    for(int i = 0; i < kLayerCount; i++)
    {
        h += css.layer_w[i] * (float)(i * 12);
    }
    return h;
}

}
