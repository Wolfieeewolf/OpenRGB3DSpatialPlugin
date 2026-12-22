// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftGame.h"
#include "MinecraftGameSettings.h"
#include "SpatialBasisUtils.h"
#include "SpatialEffect3D.h"
#include "RoomSampleMapping.h"
#include "Game/RoomSampleConfigPublisher.h"
#include "Game/RoomSampleFrameProtocol.h"
#include "Game/GameTelemetryBridge.h"
#include "GridSpaceUtils.h"
#include "GpuRoomGridOverlay.h"
#include "DisplayPlaneManager.h"
#include "DisplayPlane3D.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <mutex>

namespace MinecraftGame
{

static thread_local int tls_led_index = -1;
static thread_local int tls_led_count = 0;

void SetRenderSampleIndexContext(int led_index, int led_count)
{
    tls_led_index = led_index;
    tls_led_count = led_count;
}

void ClearRenderSampleIndexContext()
{
    tls_led_index = -1;
    tls_led_count = 0;
}

int GetRenderSampleIndex()
{
    return tls_led_index;
}

int GetRenderSampleCount()
{
    return tls_led_count;
}

unsigned long long NowMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

RGBColor LerpColor(RGBColor a, RGBColor b, float t)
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

RGBColor BlendLedTemporal(RGBColor previous, RGBColor current, unsigned int smoothing_pct)
{
    const float retention = std::clamp(smoothing_pct / 100.0f, 0.0f, 1.0f);
    if(retention <= 1.0e-4f)
    {
        return current;
    }
    // Global slider 0–100 → keep up to ~88% of the previous frame (soft, not sluggish).
    const float keep = retention * 0.88f;
    return LerpColor(current, previous, keep);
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
    }

    /* Once per update, not per LED (it locks and copies; every LED of one update sees the same frame). */
    if(new_frame)
    {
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

static bool ComputeNormalizedSampleVector(float grid_x,
                                          float grid_y,
                                          float grid_z,
                                          float origin_x,
                                          float origin_y,
                                          float origin_z,
                                          float& out_x,
                                          float& out_y,
                                          float& out_z)
{
    return SpatialBasisUtils::NormalizeDirection(
        grid_x - origin_x, grid_y - origin_y, grid_z - origin_z, out_x, out_y, out_z);
}

static float ComputeDirectionalFactorFullPose(const GameTelemetryBridge::TelemetrySnapshot& t,
                                              float dir_x,
                                              float dir_y,
                                              float dir_z,
                                              float grid_x,
                                              float grid_y,
                                              float grid_z,
                                              float origin_x,
                                              float origin_y,
                                              float origin_z,
                                              float mix,
                                              float sharpness,
                                              float min_factor)
{
    if(!t.has_player_pose || mix <= 1e-4f)
    {
        return 1.0f;
    }

    SpatialBasisUtils::BasisVectors basis = SpatialBasisUtils::BuildOrthonormalBasis(t.forward_x,
                                                                                      t.forward_y,
                                                                                      t.forward_z,
                                                                                      t.up_x,
                                                                                      t.up_y,
                                                                                      t.up_z);

    float ldx, ldy, ldz;
    if(!SpatialBasisUtils::NormalizeDirection(dir_x, dir_y, dir_z, ldx, ldy, ldz))
    {
        return 1.0f;
    }
    float lx, ly, lz;
    SpatialBasisUtils::ToLocal(basis, ldx, ldy, ldz, lx, ly, lz);

    float ox, oy, oz;
    if(!ComputeNormalizedSampleVector(grid_x, grid_y, grid_z, origin_x, origin_y, origin_z, ox, oy, oz))
    {
        return 1.0f;
    }
    const float signed_align = std::clamp(ox * lx + oy * ly + oz * lz, -1.0f, 1.0f);
    const float hemi = 0.5f * (signed_align + 1.0f);
    const float shaped = std::pow(std::clamp(hemi, 0.0f, 1.0f), std::max(0.5f, sharpness));
    return (1.0f - mix) + mix * (min_factor + (1.0f - min_factor) * shaped);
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

static float HealthStripBrightnessAlongSlots(float fill_end, float total_slots, float u01)
{
    if(total_slots < 1e-4f)
    {
        return 0.0f;
    }
    const float u = std::clamp(u01, 0.0f, 1.0f);
    float center;
    if(total_slots <= 1.0f)
    {
        center = 0.5f * total_slots;
    }
    else
    {
        center = 0.5f + u * (total_slots - 1.0f);
    }
    const float lo = center - 0.5f;
    const float hi = center + 0.5f;
    const float overlap = std::max(0.0f, std::min(hi, fill_end) - std::max(lo, 0.0f));
    const float width = hi - lo;
    if(width < 1e-6f)
    {
        return 0.0f;
    }
    return std::clamp(overlap / width, 0.0f, 1.0f);
}

static float HealthStripBrightnessIndexedLed(float fill_end, float total_slots, int led_index, int led_count, bool invert)
{
    if(led_count <= 0 || total_slots < 1e-4f)
    {
        return 0.0f;
    }
    const float n = (float)led_count;
    const float hw_lo = (float)led_index / n;
    const float hw_hi = (float)(led_index + 1) / n;
    float su_lo = invert ? (1.0f - hw_hi) : hw_lo;
    float su_hi = invert ? (1.0f - hw_lo) : hw_hi;
    if(su_lo > su_hi)
    {
        std::swap(su_lo, su_hi);
    }
    float lo = su_lo * total_slots;
    float hi = su_hi * total_slots;
    if(lo > hi)
    {
        std::swap(lo, hi);
    }
    const float overlap = std::min(hi, fill_end) - lo;
    const float width = hi - lo;
    if(width < 1e-6f)
    {
        return 0.0f;
    }
    return std::clamp(overlap / width, 0.0f, 1.0f);
}

static float HealthStripCoord01(float gx, float gy, float gz, const GridContext3D& grid, int axis_in, bool invert)
{
    const int axis = ResolveHealthStripAxis(grid, axis_in);
    float span = 1.0f;
    float pos = 0.0f;
    if(axis == 1)
    {
        span = grid.width;
        pos = gx - grid.min_x;
    }
    else if(axis == 2)
    {
        span = grid.height;
        pos = gy - grid.min_y;
    }
    else
    {
        span = grid.depth;
        pos = gz - grid.min_z;
    }
    if(span < 1e-6f)
    {
        return 0.5f;
    }
    float u = std::clamp(pos / span, 0.0f, 1.0f);
    if(invert)
    {
        u = 1.0f - u;
    }
    return u;
}

static RGBColor ApplyDamageFlashChannel(RGBColor in_color,
                                        const GameTelemetryBridge::TelemetrySnapshot& t,
                              float grid_x,
                              float grid_y,
                              float grid_z,
                              float origin_x,
                              float origin_y,
                              float origin_z,
                                        const Settings& s)
{
    if(!t.has_damage_event || t.damage_received_ms == 0)
    {
        return in_color;
    }
    const unsigned long long now = NowMs();
    const unsigned long long elapsed_ms = (now > t.damage_received_ms) ? (now - t.damage_received_ms) : 0;
    const float decay_ms = std::max(100.0f, s.damage_flash_decay_s * 1000.0f);
    const float damage_t = std::clamp(1.0f - (elapsed_ms / decay_ms), 0.0f, 1.0f);
    if(damage_t <= 0.0f)
    {
        return in_color;
    }
    const float damage_strength = std::clamp(t.damage_amount / 20.0f, 0.0f, 1.0f);
    float flash_mix = std::clamp(s.damage_flash_strength * damage_t * (0.2f + 0.8f * damage_strength), 0.0f, 1.0f);
    if(s.damage_directional_mix > 1e-4f && t.has_player_pose)
    {
        const float dir_factor = ComputeDirectionalFactorFullPose(t,
                                                                  t.damage_dir_x,
                                                                  t.damage_dir_y,
                                                                  t.damage_dir_z,
                                                                  grid_x,
                                                                  grid_y,
                                                                  grid_z,
                                                                  origin_x,
                                                                  origin_y,
                                                                  origin_z,
                                                                  std::clamp(s.damage_directional_mix, 0.0f, 1.0f),
                                                                  s.damage_dir_sharpness,
                                                                  0.10f);
        flash_mix = std::clamp(flash_mix * dir_factor, 0.0f, 1.0f);
    }
    return LerpColor(in_color, (RGBColor)0x000000FF, flash_mix);
}

RGBColor RenderColor(const GameTelemetryBridge::TelemetrySnapshot& t,
                     float grid_x,
                     float grid_y,
                     float grid_z,
                     float origin_x,
                     float origin_y,
                     float origin_z,
                     const GridContext3D& grid,
                     const Settings& s,
                     std::uint32_t channels)
{
    const RGBColor low_health = (RGBColor)0x000022FF;
    const RGBColor high_health = (RGBColor)0x0000FF22;
    const RGBColor low_hunger = (RGBColor)0x000020FF;
    const RGBColor high_hunger = (RGBColor)0x0000E0FF;
    const RGBColor low_air = (RGBColor)0x0000A0FF;
    const RGBColor high_air = (RGBColor)0x00FFC040;
    const RGBColor low_durability = (RGBColor)0x000000FF;
    const RGBColor high_durability = (RGBColor)0x0000FF60;
    RGBColor out = (RGBColor)0x00000000;
    const int lph = std::clamp(s.health_leds_per_heart, 1, 32);
    const bool have_indexed =
        s.health_per_heart_indexed && tls_led_count > 0 && tls_led_index >= 0 && tls_led_index < tls_led_count;
    const bool have_spatial =
        !s.health_per_heart_indexed && HealthStripMappingUsable(grid, s.health_strip_axis);
    const std::function<float(float, float)> strip_brightness_for = [&](float fill_end, float max_units) -> float {
        const float total_slots = max_units * (float)lph;
        if(total_slots < 0.01f || (!have_indexed && !have_spatial))
        {
            return -1.0f;
        }
        if(have_indexed)
        {
            return HealthStripBrightnessIndexedLed(fill_end, total_slots, tls_led_index, tls_led_count, s.health_strip_invert);
        }
        const float u = HealthStripCoord01(grid_x, grid_y, grid_z, grid, s.health_strip_axis, s.health_strip_invert);
        return HealthStripBrightnessAlongSlots(fill_end, total_slots, u);
    };

    if(HasChannel(channels, ChHealth) && t.has_health_state && t.hearts_max > 1e-4f)
    {
        const float max_h = std::max(t.hearts_max, 1e-4f);
        const float cur_h = std::clamp(t.hearts, 0.0f, max_h);
        const float filled_norm = std::clamp(cur_h / max_h, 0.0f, 1.0f);
        const RGBColor health_bar_color = LerpColor(low_health, high_health, filled_norm);

        if(s.health_per_heart_strip)
        {
            const float br = strip_brightness_for(cur_h * (float)lph, max_h);
            if(br < 0.0f)
            {
                const float health_norm = (t.health_max > 0.01f) ? std::clamp(t.health / t.health_max, 0.0f, 1.0f) : filled_norm;
                out = LerpColor(low_health, high_health, health_norm);
            }
            else
            {
                if(br > 1e-3f)
                {
                    out = LerpColor((RGBColor)0x00000000, health_bar_color, br);
                }
                else
                {
                    out = (RGBColor)0x00000000;
                }
            }
        }
        else if(t.health_max > 0.01f)
        {
            const float health_norm = std::clamp(t.health / t.health_max, 0.0f, 1.0f);
            out = LerpColor(low_health, high_health, health_norm);
        }
    }
    if(HasChannel(channels, ChHunger) && t.has_health_state && t.hunger_max > 0.01f)
    {
        const float hunger_norm = std::clamp(t.hunger / t.hunger_max, 0.0f, 1.0f);
        const RGBColor hunger_color = LerpColor(low_hunger, high_hunger, hunger_norm);
        if(s.hunger_per_strip)
        {
            const float br = strip_brightness_for(std::clamp(t.hunger, 0.0f, t.hunger_max) * (float)lph, t.hunger_max);
            const float mix = (br < 0.0f)
                ? std::clamp(s.hunger_mix, 0.0f, 1.0f)
                : std::clamp(br * s.hunger_mix, 0.0f, 1.0f);
            out = LerpColor(out, hunger_color, mix);
        }
        else
        {
            out = LerpColor(out, hunger_color, std::clamp(s.hunger_mix, 0.0f, 1.0f));
        }
    }
    if(HasChannel(channels, ChAir) && t.has_health_state && t.air_max > 0.01f)
    {
        const float air_norm = std::clamp(t.air / t.air_max, 0.0f, 1.0f);
        const RGBColor air_color = LerpColor(low_air, high_air, air_norm);
        if(s.air_per_strip)
        {
            const float br = strip_brightness_for(std::clamp(t.air, 0.0f, t.air_max) * (float)lph, t.air_max);
            const float mix = (br < 0.0f)
                ? std::clamp(s.air_mix, 0.0f, 1.0f)
                : std::clamp(br * s.air_mix, 0.0f, 1.0f);
            out = LerpColor(out, air_color, mix);
        }
        else
        {
            out = LerpColor(out, air_color, std::clamp(s.air_mix, 0.0f, 1.0f));
        }
    }
    if(HasChannel(channels, ChDurability) && t.has_health_state && t.has_item_durability && t.item_durability_max > 0.01f)
    {
        const float dura_norm = std::clamp(t.item_durability / t.item_durability_max, 0.0f, 1.0f);
        const RGBColor dura_color = LerpColor(low_durability, high_durability, dura_norm);
        if(s.durability_per_strip)
        {
            const float br = strip_brightness_for(std::clamp(t.item_durability, 0.0f, t.item_durability_max) * (float)lph, t.item_durability_max);
            const float mix = (br < 0.0f)
                ? std::clamp(s.durability_mix, 0.0f, 1.0f)
                : std::clamp(br * s.durability_mix, 0.0f, 1.0f);
            out = LerpColor(out, dura_color, mix);
        }
        else
        {
            out = LerpColor(out, dura_color, std::clamp(s.durability_mix, 0.0f, 1.0f));
        }
    }

    if(HasChannel(channels, ChRoomAmbilight))
    {
        bool got_room_sample = false;
        RGBColor room_rgb = (RGBColor)0;

        // Room sample grid — per-LED colour from the six game pictures drawn around the player.
        if(t.room_sample.has_frame)
        {
            room_rgb = RoomSampleMapping::SampleAtRoomGrid(t, grid_x, grid_y, grid_z, &got_room_sample);
        }

        // No fill: LEDs without a sample are left unchanged.
        if(got_room_sample)
        {
            out = room_rgb;
        }
    }

    if(HasChannel(channels, ChDamage))
    {
        out = ApplyDamageFlashChannel(out, t, grid_x, grid_y, grid_z, origin_x, origin_y, origin_z, s);
    }

    return out;
}

/* KindMinecraft slot map (keep in sync with layerColor in resources/shaders/viewport/grid_minecraft.frag):
 *  0  flags (1 strip usable, 2 invert, 4 directional damage), strip axis 1..3, health mode
 *  1  health colour (uniform / strip fallback)   2 health bar colour   3 health fill (end, slots)
 *  4..6  hunger / air / durability colour        7..9  (mix, per_strip, active)
 *  10..12 (fill end, total slots)                13 damage (flash, dir mix, sharpness)
 *  14 damage dir (player-local)                  15 cubemap origin    16 (scale, atlas size, has_frame)
 *  17 effect origin                              18 heading (degrees) */
bool FillOverlayLayer(::GpuRoomGridOverlayLayer& out,
                      const GameTelemetryBridge::TelemetrySnapshot& t,
                      const GridContext3D& grid,
                      const Settings& s,
                      std::uint32_t channels,
                      float origin_x,
                      float origin_y,
                      float origin_z)
{
    auto set3 = [&out](int slot, float a, float b, float c) {
        out.mc[slot][0] = a;
        out.mc[slot][1] = b;
        out.mc[slot][2] = c;
    };
    auto setc = [&set3](int slot, RGBColor c) {
        set3(slot, (float)RGBGetRValue(c) / 255.0f, (float)RGBGetGValue(c) / 255.0f, (float)RGBGetBValue(c) / 255.0f);
    };
    for(int slot = 0; slot < GpuRoomGridOverlayLayer::kMinecraftSlots; slot++)
    {
        out.mc[slot][0] = out.mc[slot][1] = out.mc[slot][2] = 0.0f;
    }

    const float lph = (float)std::clamp(s.health_leds_per_heart, 1, 32);
    /* Index strip mode needs each LED's order — overlay points have none, so they take the
       same fallback the LEDs use when a strip cannot be mapped. */
    const bool usable = !s.health_per_heart_indexed && HealthStripMappingUsable(grid, s.health_strip_axis);
    int flags = (usable ? 1 : 0) | (s.health_strip_invert ? 2 : 0);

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
            setc(1, LerpColor(low_health, high_health, health_norm));
            setc(2, LerpColor(low_health, high_health, filled_norm));
            set3(3, cur_h * lph, max_h * lph, 0.0f);
        }
        else if(t.health_max > 0.01f)
        {
            health_mode = 1;
            setc(1, LerpColor(low_health, high_health, std::clamp(t.health / t.health_max, 0.0f, 1.0f)));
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
        setc(4 + i, LerpColor(b.lo, b.hi, norm));
        set3(7 + i, std::clamp(b.mix, 0.0f, 1.0f), b.per_strip ? 1.0f : 0.0f, 1.0f);
        set3(10 + i, std::clamp(b.value, 0.0f, b.max) * lph, b.max * lph, 0.0f);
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
                directional = true;
            }
        }
        if(directional)
        {
            flags |= 4;
        }
        set3(13, flash, std::clamp(s.damage_directional_mix, 0.0f, 1.0f), std::max(0.5f, s.damage_dir_sharpness));
        set3(14, lx, ly, lz);
    }
    set3(0, (float)flags, (float)ResolveHealthStripAxis(grid, s.health_strip_axis), (float)health_mode);
    set3(17, origin_x, origin_y, origin_z);

    /* Room Ambilight cubemap: repack [ix][iy][face] → 2D rows (face * S + iy), cols ix. */
    const GameTelemetryBridge::RoomSampleFrameChannel& rs = t.room_sample;
    const bool room = HasChannel(channels, ChRoomAmbilight) && rs.has_frame && rs.rgba && rs.texel_flats
        && RoomSampleFrameProtocol::IsCubemapLayout(rs.size_x, rs.size_y, rs.size_z, rs.flags);
    if(room)
    {
        const int S = rs.size_x;
        {
            /* The effect field shows the whole room, but the mod only sends colours for the directions
               LEDs point in (taken from the six game pictures). Fill a small atlas so every direction takes the colour of the nearest LED
               direction (the region that LED "sees"). Which LED is nearest is worked out once
               per LED layout; each new frame is then a plain colour copy. LED colours themselves
               are untouched (they come from RoomSampleMapping on the CPU). */
            constexpr int A = 64;
            const std::size_t texels = (std::size_t)A * (std::size_t)A * 6u;
            static std::mutex atlas_mu;
            static std::vector<unsigned char> atlas;
            static std::vector<std::uint32_t> nearest; /* atlas texel -> index into this layout's LED texels */
            static std::size_t layout_key = 0;
            static unsigned int atlas_frame = 0;
            static bool atlas_valid = false;
            std::lock_guard<std::mutex> lock(atlas_mu);

            const std::vector<std::uint32_t>& flats = *rs.texel_flats;
            const std::vector<unsigned char>& cols = *rs.rgba;
            std::size_t key = (std::size_t)S * 1000003u + flats.size();
            for(std::uint32_t f : flats)
            {
                key = key * 31u + f;
            }
            if(key != layout_key || nearest.size() != texels)
            {
                layout_key = key;
                atlas_valid = false;
                nearest.assign(texels, 0u);
                std::vector<float> dirs(flats.size() * 3u);
                for(std::size_t li = 0; li < flats.size(); ++li)
                {
                    const std::size_t flat = flats[li];
                    const int face = (int)(flat % 6u);
                    const std::size_t t = flat / 6u;
                    const int iy = (int)(t % (std::size_t)S);
                    const int ix = (int)(t / (std::size_t)S);
                    RoomSampleFrameProtocol::CubemapUvToDirection(face, (ix + 0.5f) / (float)S, (iy + 0.5f) / (float)S,
                                                                  dirs[li * 3], dirs[li * 3 + 1], dirs[li * 3 + 2]);
                    const float len = std::sqrt(dirs[li * 3] * dirs[li * 3] + dirs[li * 3 + 1] * dirs[li * 3 + 1]
                                                + dirs[li * 3 + 2] * dirs[li * 3 + 2]);
                    if(len > 1e-6f)
                    {
                        dirs[li * 3] /= len;
                        dirs[li * 3 + 1] /= len;
                        dirs[li * 3 + 2] /= len;
                    }
                }
                for(int face = 0; face < 6 && !flats.empty(); ++face)
                {
                    for(int iy = 0; iy < A; ++iy)
                    {
                        for(int ix = 0; ix < A; ++ix)
                        {
                            float dx = 0.0f;
                            float dy = 0.0f;
                            float dz = 0.0f;
                            RoomSampleFrameProtocol::CubemapUvToDirection(face, (ix + 0.5f) / (float)A, (iy + 0.5f) / (float)A,
                                                                          dx, dy, dz);
                            const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
                            if(len > 1e-6f)
                            {
                                dx /= len;
                                dy /= len;
                                dz /= len;
                            }
                            float best = -2.0f;
                            std::uint32_t best_i = 0;
                            for(std::size_t li = 0; li < flats.size(); ++li)
                            {
                                const float d = dx * dirs[li * 3] + dy * dirs[li * 3 + 1] + dz * dirs[li * 3 + 2];
                                if(d > best)
                                {
                                    best = d;
                                    best_i = (std::uint32_t)li;
                                }
                            }
                            nearest[((std::size_t)face * A + (std::size_t)iy) * A + (std::size_t)ix] = best_i;
                        }
                    }
                }
            }
            if(!atlas_valid || atlas_frame != rs.frame_id || atlas.size() != texels * 4u)
            {
                atlas.assign(texels * 4u, 0);
                if(!flats.empty() && cols.size() >= flats.size() * 4u)
                {
                    for(std::size_t ti = 0; ti < texels; ++ti)
                    {
                        const std::size_t c = (std::size_t)nearest[ti] * 4u;
                        std::copy(cols.begin() + (std::ptrdiff_t)c, cols.begin() + (std::ptrdiff_t)(c + 4u),
                                  atlas.begin() + (std::ptrdiff_t)(ti * 4u));
                    }
                }
                atlas_frame = rs.frame_id;
                atlas_valid = true;
            }
            out.tex_w = A;
            out.tex_h = A * 6;
            out.atlas_rgba = atlas;
            set3(15, rs.effect_origin_x, rs.effect_origin_y, rs.effect_origin_z);
            set3(18, rs.heading_offset_deg, 0.0f, 0.0f);
            set3(16, std::clamp(rs.room_to_world_scale, 0.005f, 0.80f), (float)A, 1.0f);
        }
    }
    if(out.atlas_rgba.empty())
    {
        out.tex_w = 1;
        out.tex_h = 1;
        out.atlas_rgba.assign(4, 0);
    }
    return true;
}

}
