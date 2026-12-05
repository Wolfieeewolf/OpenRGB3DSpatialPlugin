// SPDX-License-Identifier: GPL-2.0-or-later

#include "RoomSampleMapping.h"
#include "Game/RoomSampleFrameProtocol.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace RoomSampleMapping
{
static float SampleChannel(const GameTelemetryBridge::RoomSampleFrameChannel& rs,
                           int ix,
                           int iy,
                           int iz,
                           int channel)
{
    if(ix < 0 || iy < 0 || iz < 0 || ix >= rs.size_x || iy >= rs.size_y || iz >= rs.size_z)
    {
        return 0.0f;
    }
    if(!rs.rgba || !rs.texel_flats)
    {
        return 0.0f;
    }
    const std::uint32_t flat = (std::uint32_t)((((std::size_t)ix * (std::size_t)rs.size_y + (std::size_t)iy)
                                                * (std::size_t)rs.size_z)
                                               + (std::size_t)iz);
    const std::vector<std::uint32_t>& flats = *rs.texel_flats;
    const std::vector<std::uint32_t>::const_iterator it = std::lower_bound(flats.begin(), flats.end(), flat);
    if(it == flats.end() || *it != flat)
    {
        return 0.0f; /* not an LED texel */
    }
    const std::size_t bi = (std::size_t)(it - flats.begin()) * 4u + (std::size_t)channel;
    return bi < rs.rgba->size() ? (float)(*rs.rgba)[bi] / 255.0f : 0.0f;
}

static RGBColor PackRgb(float r, float g, float b, float a, bool& out_valid)
{
    out_valid = false;
    if(a <= 0.02f)
    {
        return (RGBColor)0;
    }
    const float inv = 1.0f / a;
    const int r8 = (int)std::lround(std::clamp(r * inv, 0.0f, 1.0f) * 255.0f);
    const int g8 = (int)std::lround(std::clamp(g * inv, 0.0f, 1.0f) * 255.0f);
    const int b8 = (int)std::lround(std::clamp(b * inv, 0.0f, 1.0f) * 255.0f);
    out_valid = true;
    return (RGBColor)((b8 << 16) | (g8 << 8) | r8);
}

/** Nearest cubemap texel — matches LED-mapped fill (no bilinear flash at high face sizes). */
static RGBColor NearestFaceSample(const GameTelemetryBridge::RoomSampleFrameChannel& rs,
                                  int face,
                                  float u,
                                  float v,
                                  bool& out_valid)
{
    out_valid = false;
    if(face < 0 || face >= rs.size_z || rs.size_x <= 0 || rs.size_y <= 0)
    {
        return (RGBColor)0;
    }

    const float gu = std::clamp(u, 0.0f, 1.0f) * (float)rs.size_x - 0.5f;
    const float gv = std::clamp(v, 0.0f, 1.0f) * (float)rs.size_y - 0.5f;
    const int iu0 = std::clamp((int)std::lround(gu), 0, rs.size_x - 1);
    const int iv0 = std::clamp((int)std::lround(gv), 0, rs.size_y - 1);

    auto try_texel = [&](int iu, int iv) -> RGBColor {
        const float a = SampleChannel(rs, iu, iv, face, 3);
        if(a <= 0.02f)
        {
            return (RGBColor)0;
        }
        return PackRgb(SampleChannel(rs, iu, iv, face, 0) * a,
                       SampleChannel(rs, iu, iv, face, 1) * a,
                       SampleChannel(rs, iu, iv, face, 2) * a,
                       a,
                       out_valid);
    };

    RGBColor c = try_texel(iu0, iv0);
    if(out_valid)
    {
        return c;
    }

    // Stride-sampled important sets leave empty gaps on dense wallpaper matrices —
    // borrow the nearest filled neighbour before painting black.
    for(int radius = 1; radius <= 3; ++radius)
    {
        for(int dv = -radius; dv <= radius; ++dv)
        {
            for(int du = -radius; du <= radius; ++du)
            {
                if(du == 0 && dv == 0)
                {
                    continue;
                }
                if(std::max(std::abs(du), std::abs(dv)) != radius)
                {
                    continue;
                }
                const int iu = iu0 + du;
                const int iv = iv0 + dv;
                if(iu < 0 || iv < 0 || iu >= rs.size_x || iv >= rs.size_y)
                {
                    continue;
                }
                c = try_texel(iu, iv);
                if(out_valid)
                {
                    return c;
                }
            }
        }
    }
    return (RGBColor)0;
}

static RGBColor CubemapSample(const GameTelemetryBridge::RoomSampleFrameChannel& rs,
                              float grid_x,
                              float grid_y,
                              float grid_z,
                              bool& out_valid)
{
    out_valid = false;
    if(!RoomSampleFrameProtocol::IsCubemapLayout(rs.size_x, rs.size_y, rs.size_z, rs.flags))
    {
        return (RGBColor)0;
    }

    const float scale = std::clamp(rs.room_to_world_scale, 0.005f, 0.80f);
    const float eff_ox = rs.effect_origin_x;
    const float eff_oy = rs.effect_origin_y;
    const float eff_oz = rs.effect_origin_z;

    float dx = (grid_x - eff_ox) * scale;
    float dy = (grid_y - eff_oy) * scale;
    float dz = (eff_oz - grid_z) * scale;
    RoomSampleFrameProtocol::ApplyHeading(rs.heading_offset_deg, dx, dz);
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if(len <= 1e-5f)
    {
        return (RGBColor)0;
    }
    dx /= len;
    dy /= len;
    dz /= len;

    int face = 0;
    float u = 0.0f;
    float v = 0.0f;
    RoomSampleFrameProtocol::DirectionToCubemapUv(dx, dy, dz, face, u, v);
    return NearestFaceSample(rs, face, u, v, out_valid);
}

RGBColor SampleAtRoomGrid(const GameTelemetryBridge::TelemetrySnapshot& telemetry,
                          float grid_x,
                          float grid_y,
                          float grid_z,
                          bool* out_got_sample)
{
    if(out_got_sample)
    {
        *out_got_sample = false;
    }

    const GameTelemetryBridge::RoomSampleFrameChannel& rs = telemetry.room_sample;
    if(!rs.has_frame || rs.size_x <= 0 || rs.size_y <= 0 || rs.size_z <= 0 || !rs.rgba || rs.rgba->empty()
       || !rs.texel_flats)
    {
        return (RGBColor)0;
    }

    bool valid = false;
    const RGBColor out = CubemapSample(rs, grid_x, grid_y, grid_z, valid);
    if(!valid)
    {
        return (RGBColor)0;
    }

    if(out_got_sample)
    {
        *out_got_sample = true;
    }
    return out;
}

}
