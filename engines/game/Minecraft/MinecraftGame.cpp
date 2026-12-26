// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftGame.h"
#include "MinecraftGameSettings.h"
#include "SpatialBasisUtils.h"
#include "SpatialEffect3D.h"
#include "Game/RoomSampleConfigPublisher.h"
#include "Game/RoomSampleFrameProtocol.h"
#include "Game/GameTelemetryBridge.h"
#include "GridSpaceUtils.h"
#include "GpuRoomGridOverlay.h"
#include "DisplayPlaneManager.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace MinecraftGame
{

static unsigned long long NowMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

static RGBColor LerpColor(RGBColor a, RGBColor b, float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    const int ar = (int)RGBGetRValue(a);
    const int ag = (int)RGBGetGValue(a);
    const int ab = (int)RGBGetBValue(a);
    const int br = (int)RGBGetRValue(b);
    const int bg = (int)RGBGetGValue(b);
    const int bb = (int)RGBGetBValue(b);
    const int rr = (int)(ar + (br - ar) * t);
    const int rg = (int)(ag + (bg - ag) * t);
    const int rb = (int)(ab + (bb - ab) * t);
    return ToRGBColor(rr, rg, rb);
}

static float ComputeRoomToWorldScale(const GridContext3D& grid, float blocks_per_m)
{
    const float bpm = std::max(0.05f, blocks_per_m);
    const float mm_per_block = 1000.0f / bpm;
    const float grid_mm = SafeGridScaleMm(grid.grid_scale_mm);
    const float grid_units_per_block = mm_per_block / grid_mm;
    if(grid_units_per_block < 1e-3f)
    {
        return 0.18f;
    }
    return 1.0f / grid_units_per_block;
}

const GameTelemetryBridge::TelemetrySnapshot& PrepareRenderFrame(const GridContext3D& grid,
                                                                 const Settings& settings,
                                                                 std::uint32_t channels,
                                                                 float origin_x,
                                                                 float origin_y,
                                                                 float origin_z)
{
    struct FrameState
    {
        std::uint64_t prepared_sequence = UINT64_MAX;
        bool room_config_published = false;
    };
    static thread_local FrameState state;
    static thread_local GameTelemetryBridge::TelemetrySnapshot snapshot;

    const bool preview_pass = (grid.render_sequence == 0);
    const bool new_frame = preview_pass || state.prepared_sequence != grid.render_sequence;

    if(new_frame)
    {
        if(!preview_pass)
        {
            state.prepared_sequence = grid.render_sequence;
        }
        state.room_config_published = false;
        /* One copy per update: every layer sees the same moment. */
        snapshot = GameTelemetryBridge::GetTelemetrySnapshot();
    }

    if(HasChannel(channels, ChRoomAmbilight) && !state.room_config_published)
    {
        const float blocks_per_m =
            snapshot.has_player_blocks_per_m ? snapshot.player_blocks_per_m : 1.0f;
        const float room_scale = ComputeRoomToWorldScale(grid, blocks_per_m);
        RoomSampleConfigPublisher::PublishIfNeeded(grid, settings, origin_x, origin_y, origin_z, room_scale);
        state.room_config_published = true;
    }

    return snapshot;
}

static int ResolveHealthStripAxis(const GridContext3D& grid, int axis_in)
{
    if(axis_in >= 1 && axis_in <= 3)
    {
        return axis_in;
    }
    if(grid.width >= grid.height && grid.width >= grid.depth)
    {
        return 1;
    }
    if(grid.height >= grid.depth)
    {
        return 2;
    }
    return 3;
}

static bool HealthStripMappingUsable(const GridContext3D& grid, int axis_in)
{
    const int axis = ResolveHealthStripAxis(grid, axis_in);
    const float span = (axis == 1) ? grid.width : (axis == 2 ? grid.height : grid.depth);
    return span > 1e-4f;
}

/** The middle of a cubemap texel, as a direction. */
static Vector3D TexelDirection(int face, int x, int y, int edge)
{
    float dx = 0.0f;
    float dy = 0.0f;
    float dz = 0.0f;
    RoomSampleFrameProtocol::CubemapUvToDirection(face, ((float)x + 0.5f) / (float)edge, ((float)y + 0.5f) / (float)edge,
                                                  dx, dy, dz);
    return {dx, dy, dz};
}

/** Which of the mod's colours each texel of the room grid's cube takes. The mod sends one for each
 *  while the grid shows; until it does, a direction takes the colour of the light nearest to it. */
static std::vector<std::uint32_t> GridEntries(const GameTelemetryBridge::RoomSampleFrameChannel& rs)
{
    constexpr int kEdge = RoomSampleFrameProtocol::kGridCubeEdge;
    const std::vector<std::uint32_t>& flats = *rs.texel_flats; /* sorted */
    std::vector<std::uint32_t> entries;
    entries.reserve((std::size_t)(kEdge * kEdge * 6));
    std::vector<Vector3D> sent; /* only worked out when needed */
    for(int i = 0; i < kEdge * kEdge * 6; ++i)
    {
        const int face = i / (kEdge * kEdge);
        const int x    = i % kEdge;
        const int y    = i / kEdge % kEdge;
        const std::uint32_t flat = RoomSampleFrameProtocol::GridTexelFlat(face, x, y, rs.size_x);
        const std::vector<std::uint32_t>::const_iterator found = std::lower_bound(flats.begin(), flats.end(), flat);
        if(found != flats.end() && *found == flat)
        {
            entries.push_back((std::uint32_t)(found - flats.begin()));
            continue;
        }
        if(sent.empty())
        {
            for(const std::uint32_t light : flats) /* (x * size + y) * 6 + face */
            {
                const int cell = (int)(light / 6u);
                sent.push_back(TexelDirection((int)(light % 6u), cell / rs.size_x, cell % rs.size_x, rs.size_x));
            }
        }
        const Vector3D d = TexelDirection(face, x, y, kEdge);
        float         best    = -2.0f;
        std::uint32_t nearest = 0;
        for(std::size_t light = 0; light < sent.size(); ++light)
        {
            const float closeness = d.x * sent[light].x + d.y * sent[light].y + d.z * sent[light].z;
            if(closeness > best)
            {
                best    = closeness;
                nearest = (std::uint32_t)light;
            }
        }
        entries.push_back(nearest);
    }
    return entries;
}

/** Room Ambilight for the room grid. Which colour goes where only changes with the layout; each new
 *  frame is then a plain copy. */
static const std::vector<unsigned char>& GridCubemap(const GameTelemetryBridge::RoomSampleFrameChannel& rs,
                                                     std::size_t layout)
{
    static std::vector<std::uint32_t>                      entries;
    static std::size_t                                     entries_layout = 0;
    static std::vector<unsigned char>                      cubemap;
    static std::weak_ptr<const std::vector<unsigned char>> cubemap_of;

    if(entries.empty() || entries_layout != layout)
    {
        entries        = GridEntries(rs);
        entries_layout = layout;
        cubemap_of.reset();
    }
    if(cubemap_of.lock() != rs.rgba)
    {
        cubemap.resize(entries.size() * 4u);
        for(std::size_t i = 0; i < entries.size(); ++i)
        {
            std::memcpy(&cubemap[i * 4u], &(*rs.rgba)[(std::size_t)entries[i] * 4u], 4u);
        }
        cubemap_of = rs.rgba;
    }
    return cubemap;
}

/** Room Ambilight for the lights: which of the mod's colours each texel of the cubemap has (minecraft.frag,
 *  mcTexel). Only a new layout changes it. */
static EffectGpu::InputRef CubemapEntries(const GameTelemetryBridge::RoomSampleFrameChannel& rs, std::size_t layout)
{
    static EffectGpu::InputRef entries;
    static std::size_t         entries_layout = 0;
    if(entries && entries_layout == layout)
    {
        return entries;
    }
    const std::size_t edge = (std::size_t)rs.size_x;
    const std::shared_ptr<EffectGpu::Input> made = std::make_shared<EffectGpu::Input>();
    made->width  = rs.size_x;
    made->height = rs.size_x * 6;
    made->pixels = QByteArray((qsizetype)(edge * edge * 6u * 4u), '\0');
    for(std::size_t i = 0; i < rs.texel_flats->size(); ++i)
    {
        const std::size_t flat = (*rs.texel_flats)[i]; /* (x * edge + y) * 6 + face */
        const std::size_t cell = flat / 6u;
        const std::size_t at   = ((flat % 6u * edge + cell % edge) * edge + cell / edge) * 4u;
        if(at + 4u > (std::size_t)made->pixels.size())
        {
            continue;
        }
        char* const to = made->pixels.data() + at;
        to[0] = (char)(i & 0xFFu);
        to[1] = (char)((i >> 8) & 0xFFu);
        to[2] = (char)((i >> 16) & 0xFFu);
        to[3] = (char)0xFF;
    }
    entries        = made;
    entries_layout = layout;
    return entries;
}

static EffectGpu::InputRef CubemapColors(const GameTelemetryBridge::RoomSampleFrameChannel& rs)
{
    static EffectGpu::InputRef                                 colors;
    static std::weak_ptr<const std::vector<unsigned char>>     colors_of;
    if(!colors || colors_of.lock() != rs.rgba)
    {
        const std::shared_ptr<EffectGpu::Input> list = EffectGpu::MakeList((int)(rs.rgba->size() / 4u));
        float* const to = reinterpret_cast<float*>(list->pixels.data());
        for(std::size_t i = 0; i < rs.rgba->size() / 4u * 4u; ++i)
        {
            to[i] = (float)(*rs.rgba)[i] / 255.0f;
        }
        colors    = list;
        colors_of = rs.rgba;
    }
    return colors;
}

static void Set(::GpuRoomGridOverlayLayer& out, int slot, float a, float b, float c)
{
    out.own[slot][0] = a;
    out.own[slot][1] = b;
    out.own[slot][2] = c;
}

static void Set(::GpuRoomGridOverlayLayer& out, int slot, RGBColor c)
{
    Set(out, slot, (float)RGBGetRValue(c) / 255.0f, (float)RGBGetGValue(c) / 255.0f, (float)RGBGetBValue(c) / 255.0f);
}

/* What `own` holds for resources/shaders/layers/minecraft.frag:
 *  0  flags (1 bar along the room, 2 other way round, 4 directional damage, 8 bar along each device's
 *     own lights), bar axis 1..3, health mode
 *  1  health colour (uniform / no bar here)      2 health bar colour   3 health fill (end, slots)
 *  4..6  hunger / air / durability colour        7..9  (mix, as a bar, active)
 *  10..12 (fill end, total slots)                13 damage (flash, dir mix, sharpness)
 *   14 damage dir (in the room)                   15 cubemap origin    16 (scale, cubemap edge, has_frame)
 *  17 effect origin                              18 (heading in degrees, colour boost, real distance) */
void FillLayer(::GpuRoomGridOverlayLayer& out,
               const GameTelemetryBridge::TelemetrySnapshot& t,
               const GridContext3D& grid,
               const Settings& s,
               std::uint32_t channels,
               float origin_x,
               float origin_y,
               float origin_z,
               bool for_lights)
{
    if(!for_lights && HasChannel(channels, ChRoomAmbilight))
    {
        RoomSampleConfigPublisher::NoteGridDrawn();
    }
    const float lph = (float)std::clamp(s.health_leds_per_heart, 1, 32);
    /* A bar along each device's own lights has no place on the room grid: that shows one plain colour. */
    const bool usable = !s.health_per_heart_indexed && HealthStripMappingUsable(grid, s.health_strip_axis);
    int flags = (usable ? 1 : 0) | (s.health_strip_invert ? 2 : 0) | (s.health_per_heart_indexed ? 8 : 0);

    int health_mode = 0;
    if(HasChannel(channels, ChHealth) && t.has_health_state && t.hearts_max > 1e-4f)
    {
        const float max_h = std::max(t.hearts_max, 1e-4f);
        const float cur_h = std::clamp(t.hearts, 0.0f, max_h);
        const float filled_norm = std::clamp(cur_h / max_h, 0.0f, 1.0f);
        const RGBColor low_health = (RGBColor)0x000022FF;
        const RGBColor high_health = (RGBColor)0x0000FF22;
        if(s.health_per_heart_strip)
        {
            health_mode = 2;
            const float health_norm = (t.health_max > 0.01f) ? std::clamp(t.health / t.health_max, 0.0f, 1.0f) : filled_norm;
            Set(out, 1, LerpColor(low_health, high_health, health_norm));
            Set(out, 2, LerpColor(low_health, high_health, filled_norm));
            Set(out, 3, cur_h * lph, max_h * lph, 0.0f);
        }
        else if(t.health_max > 0.01f)
        {
            health_mode = 1;
            Set(out, 1, LerpColor(low_health, high_health, std::clamp(t.health / t.health_max, 0.0f, 1.0f)));
        }
    }

    struct Bar
    {
        bool active;
        bool per_strip;
        float mix;
        float value;
        float max;
        RGBColor lo;
        RGBColor hi;
    };
    const Bar bars[3] = {
        {HasChannel(channels, ChHunger) && t.has_health_state && t.hunger_max > 0.01f, s.hunger_per_strip, s.hunger_mix,
         t.hunger, t.hunger_max, (RGBColor)0x000020FF, (RGBColor)0x0000E0FF},
        {HasChannel(channels, ChAir) && t.has_health_state && t.air_max > 0.01f, s.air_per_strip, s.air_mix,
         t.air, t.air_max, (RGBColor)0x0000A0FF, (RGBColor)0x00FFC040},
        {HasChannel(channels, ChDurability) && t.has_health_state && t.has_item_durability && t.item_durability_max > 0.01f,
         s.durability_per_strip, s.durability_mix, t.item_durability, t.item_durability_max,
         (RGBColor)0x000000FF, (RGBColor)0x0000FF60},
    };
    for(int i = 0; i < 3; ++i)
    {
        const Bar& b = bars[i];
        if(!b.active)
        {
            continue;
        }
        const float norm = std::clamp(b.value / b.max, 0.0f, 1.0f);
        Set(out, 4 + i, LerpColor(b.lo, b.hi, norm));
        Set(out, 7 + i, std::clamp(b.mix, 0.0f, 1.0f), b.per_strip ? 1.0f : 0.0f, 1.0f);
        Set(out, 10 + i, std::clamp(b.value, 0.0f, b.max) * lph, b.max * lph, 0.0f);
    }

    if(HasChannel(channels, ChDamage) && t.has_damage_event && t.damage_received_ms != 0)
    {
        const unsigned long long now = NowMs();
        const unsigned long long elapsed_ms = (now > t.damage_received_ms) ? (now - t.damage_received_ms) : 0;
        const float decay_ms = std::max(100.0f, s.damage_flash_decay_s * 1000.0f);
        const float damage_t = std::clamp(1.0f - (elapsed_ms / decay_ms), 0.0f, 1.0f);
        const float damage_strength = std::clamp(t.damage_amount / 20.0f, 0.0f, 1.0f);
        const float flash = (damage_t > 0.0f)
            ? std::clamp(s.damage_flash_strength * damage_t * (0.2f + 0.8f * damage_strength), 0.0f, 1.0f)
            : 0.0f;
        float lx = 0.0f, ly = 0.0f, lz = 0.0f;
        bool directional = false;
        if(flash > 0.0f && s.damage_directional_mix > 1e-4f && t.has_player_pose)
        {
            const SpatialBasisUtils::BasisVectors basis = SpatialBasisUtils::BuildOrthonormalBasis(
                t.forward_x, t.forward_y, t.forward_z, t.up_x, t.up_y, t.up_z);
            float ndx, ndy, ndz;
            if(SpatialBasisUtils::NormalizeDirection(t.damage_dir_x, t.damage_dir_y, t.damage_dir_z, ndx, ndy, ndz))
            {
                SpatialBasisUtils::ToLocal(basis, ndx, ndy, ndz, lx, ly, lz);
                lz = -lz; /* straight ahead in the game is the room's front wall, -Z */
                directional = true;
            }
        }
        if(directional)
        {
            flags |= 4;
        }
        Set(out, 13, flash, std::clamp(s.damage_directional_mix, 0.0f, 1.0f), std::max(0.5f, s.damage_dir_sharpness));
        Set(out, 14, lx, ly, lz);
    }
    Set(out, 0, (float)flags, (float)ResolveHealthStripAxis(grid, s.health_strip_axis), (float)health_mode);
    Set(out, 17, origin_x, origin_y, origin_z);

    const GameTelemetryBridge::RoomSampleFrameChannel& rs = t.room_sample;
    if(HasChannel(channels, ChRoomAmbilight) && rs.has_frame && rs.rgba && rs.texel_flats && !rs.texel_flats->empty()
       && rs.rgba->size() >= rs.texel_flats->size() * 4u
       && RoomSampleFrameProtocol::IsCubemapLayout(rs.size_x, rs.size_y, rs.size_z, rs.flags))
    {
        std::size_t layout = (std::size_t)rs.size_x * 1000003u + rs.texel_flats->size();
        for(const std::uint32_t flat : *rs.texel_flats)
        {
            layout = layout * 31u + flat;
        }
        constexpr int kGridEdge = RoomSampleFrameProtocol::kGridCubeEdge;
        if(for_lights)
        {
            out.lights_picture = CubemapEntries(rs, layout);
            out.lights_list    = CubemapColors(rs);
        }
        else
        {
            out.tex_w      = kGridEdge;
            out.tex_h      = kGridEdge * 6;
            out.atlas_rgba = GridCubemap(rs, layout);
        }
        Set(out, 15, rs.effect_origin_x, rs.effect_origin_y, rs.effect_origin_z);
        Set(out, 16, std::clamp(rs.room_to_world_scale, 0.005f, 0.80f), (float)(for_lights ? rs.size_x : kGridEdge), 1.0f);
        Set(out, 18, rs.heading_offset_deg, s.room_ambilight_colour_boost, s.room_ambilight_real_distance);
    }
    if(out.atlas_rgba.empty())
    {
        out.tex_w = 1;
        out.tex_h = 1;
        out.atlas_rgba.assign(4, 0);
    }
}

}
