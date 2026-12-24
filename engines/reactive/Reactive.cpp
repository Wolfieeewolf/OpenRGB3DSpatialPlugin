// SPDX-License-Identifier: GPL-2.0-or-later

#include "Reactive.h"
#include "ReactiveInputManager.h"
#include "EffectSliderRow.h"
#include "EffectListManager3D.h"
#include "PlayerEngines.h"
#include "GpuRoomGridOverlay.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

static constexpr int kMaxWaves = 32;
static constexpr float kMinLifetime = 0.20f;
static constexpr float kMaxLifetime = 1.05f;

static float TravelRadius(float travel01, float spacing, float spread, float zone_diag)
{
    const float one = std::max(spacing * 1.15f, 1.0e-4f);
    const float nearby = spacing * 3.5f;
    const float device = std::max(spread * 1.08f, nearby);
    const float room = std::max(zone_diag, device);
    const float t = std::clamp(travel01, 0.0f, 1.0f);
    if(t <= 0.22f)
    {
        const float u = t / 0.22f;
        return one + (nearby - one) * u;
    }
    if(t <= 0.55f)
    {
        const float u = (t - 0.22f) / 0.33f;
        return nearby + (device - nearby) * u;
    }
    const float u = (t - 0.55f) / 0.45f;
    return device + (room - device) * u;
}

static float WaveLifetimeSec(float speed01)
{
    const float speed_k = std::clamp(speed01, 0.0f, 1.0f);
    return kMinLifetime + (kMaxLifetime - kMinLifetime) * (1.0f - speed_k);
}

static void NormalizeWaveMetrics(float& spread, float& spacing, float zone_diag)
{
    if(spread < 1.0e-4f)
    {
        spread = std::max(0.10f * zone_diag, spacing * 8.0f);
    }
    if(spacing < 1.0e-5f)
    {
        spacing = std::max(spread * 0.07f, 0.008f * zone_diag);
    }
}

static float WaveExpandSpeed(float spacing, float spread, float zone_diag, float speed01)
{
    NormalizeWaveMetrics(spread, spacing, zone_diag);
    const float pace = std::max(WaveLifetimeSec(speed01), 1.0e-3f);
    const float local_ref = TravelRadius(0.40f, spacing, spread, zone_diag);
    const float local_expand = local_ref / pace;
    const float snap_expand = std::max(zone_diag, local_ref) / pace;
    const float t = std::clamp(speed01, 0.0f, 1.0f);
    const float boost = (t <= 0.32f) ? 0.0f : (t - 0.32f) / 0.68f;
    const float b = boost * boost;
    return local_expand + (snap_expand - local_expand) * b;
}

namespace
{
struct WaveKinematics
{
    float expand = 0.0f;
    float lifetime = 0.0f;
    float travel = 0.0f;
};
} // namespace

static WaveKinematics ComputeWaveKinematics(float spacing,
                                            float spread,
                                            float zone_diag,
                                            float speed01,
                                            int travel_pct,
                                            int look_mode)
{
    NormalizeWaveMetrics(spread, spacing, zone_diag);
    WaveKinematics k;
    k.travel = TravelRadius(travel_pct / 100.0f, spacing, spread, zone_diag);
    k.expand = WaveExpandSpeed(spacing, spread, zone_diag, speed01);
    // Collapsed radius=0 lights the entire along=0 locus (full plane for Axis/Cross).
    // Every pulse starts as a small shell near the key, then expands to travel.
    const float r_min = std::max(spacing * 0.28f, 1.0e-4f);
    if(look_mode == 2)
    {
        k.expand *= 1.85f;
        const float punch = 0.14f + 0.16f * (1.0f - std::clamp(speed01, 0.0f, 1.0f));
        k.lifetime = std::min(std::max(k.travel - r_min, r_min) / std::max(k.expand, 1.0e-6f), punch);
    }
    else if(look_mode == 3)
    {
        const float punch = 0.10f + 0.12f * (1.0f - std::clamp(speed01, 0.0f, 1.0f));
        k.lifetime = punch;
        k.expand = std::max(k.travel - r_min, r_min) / std::max(punch, 1.0e-4f);
    }
    else
    {
        k.lifetime = std::max(k.travel - r_min, r_min) / std::max(k.expand, 1.0e-6f);
    }
    return k;
}

static float WaveTravelLifetime(float spacing, float spread, float zone_diag, float speed01, int travel_pct, int look_mode)
{
    return ComputeWaveKinematics(spacing, spread, zone_diag, speed01, travel_pct, look_mode).lifetime;
}

static float RingSigma(float width01, float spacing, float spread, float zone_diag)
{
    const float t = std::clamp(width01, 0.0f, 1.0f);
    const float thin = spacing * 0.035f;
    // Cap thickness against spacing so a large device spread cannot turn every new
    // pulse into a device-wide blob that reads as a full restart.
    const float thick_cap = std::max(spacing * 18.0f, zone_diag * 0.08f);
    const float thick = std::min(std::max(spread * 0.55f, spacing * 8.0f), thick_cap);
    return thin + (std::max(thick, thin) - thin) * (t * t);
}

namespace
{
/** Everything about one wave at one instant that is the same everywhere in the room. */
struct WaveFrame
{
    bool  valid = false;      /* metrics usable */
    bool  active = false;     /* age <= lifetime: travelling front is drawn */
    float age = 0.0f;
    float radius = 0.0f;
    float sigma = 1.0e-5f;
    float expand_inst = 0.0f;
    float gain = 0.0f;        /* envelope * distance_fade * strength */
    float core_amp = 0.0f;    /* 0 for Ring / Double looks */
    float core_sigma = 1.0e-5f;
    float glow_amp = 0.0f;    /* press glow amplitude at this age (0 = off) */
    float glow_sigma = 1.0e-4f;
    float travel = 1.0e-4f;
};
} // namespace

static WaveFrame ComputeWaveFrame(float spread_in,
                                  float spacing_in,
                                  float birth_time,
                                  float strength,
                                  float time,
                                  float speed01,
                                  int look_mode,
                                  int travel_pct,
                                  int ring_width_pct,
                                  int accel_pct,
                                  int distance_fade_pct,
                                  int press_glow_pct,
                                  int press_glow_deci_sec,
                                  float zone_diag)
{
    WaveFrame f;
    f.age = std::max(0.0f, time - birth_time);

    float spread = spread_in;
    float spacing = spacing_in;
    NormalizeWaveMetrics(spread, spacing, zone_diag);
    if(spread < 1.0e-4f || spacing < 1.0e-5f)
    {
        return f;
    }
    f.valid = true;

    const WaveKinematics motion =
        ComputeWaveKinematics(spacing, spread, zone_diag, speed01, travel_pct, look_mode);
    const float expand = motion.expand;
    const float lifetime = motion.lifetime;
    const float travel = std::max(motion.travel, 1.0e-4f);
    f.travel = travel;
    const float width01 = std::clamp(ring_width_pct / 100.0f, 0.0f, 1.0f);
    f.sigma = std::max(1.0e-5f, RingSigma(width01, spacing, spread, zone_diag));
    const float r_min = std::max(spacing * 0.28f, 1.0e-4f);
    f.expand_inst = expand;

    if(f.age <= lifetime)
    {
        f.active = true;
        // Accel: start slow near the key, then pick up speed toward full travel.
        // power 1 = constant; up to ~3 = strong ease-in on distance.
        const float u = std::clamp(f.age / std::max(lifetime, 1.0e-5f), 0.0f, 1.0f);
        const float accel01 = std::clamp(accel_pct / 100.0f, 0.0f, 1.0f);
        const float power = 1.0f + accel01 * 2.0f;
        const float eased = std::pow(u, power);
        f.radius = std::min(travel, r_min + (travel - r_min) * eased);
        // Instantaneous expand for solid/shock trail clear (dr/dt).
        const float du_dt = 1.0f / std::max(lifetime, 1.0e-5f);
        const float deed_du = power * std::pow(std::max(u, 1.0e-4f), power - 1.0f);
        f.expand_inst = std::max((travel - r_min) * deed_du * du_dt, expand * 0.15f);

        f.core_sigma = std::max(1.0e-5f, spacing * 0.55f);
        f.core_amp = (look_mode == 0 || look_mode == 4) ? 0.0f : std::exp(-f.age / 0.08f);

        float envelope = 1.0f;
        if(look_mode == 2)
        {
            const float remain = 1.0f - u;
            envelope = remain * remain;
        }
        else if(look_mode == 3)
        {
            envelope = std::exp(-f.age / std::max(lifetime * 0.55f, 1.0e-4f));
        }
        else if(look_mode == 1)
        {
            if(u > 0.52f)
            {
                envelope = 1.0f - (u - 0.52f) / 0.48f;
            }
        }
        else if(u > 0.72f)
        {
            envelope = 1.0f - (u - 0.72f) / 0.28f;
        }

        // Fade the traveling front as it gets farther from the press.
        const float fade01 = std::clamp(distance_fade_pct / 100.0f, 0.0f, 1.0f);
        const float progress = std::clamp((f.radius - r_min) / std::max(travel - r_min, 1.0e-4f), 0.0f, 1.0f);
        const float distance_fade = 1.0f - fade01 * progress * progress;
        f.gain = envelope * distance_fade * strength;
    }

    // Optional sticky glow on/near the pressed key (independent of the traveling shell).
    const float glow_amt = std::clamp(press_glow_pct / 100.0f, 0.0f, 1.0f);
    if(glow_amt > 1.0e-4f)
    {
        const float glow_tau = std::clamp(press_glow_deci_sec / 10.0f, 0.1f, 12.0f);
        f.glow_sigma = std::max(spacing * (0.85f + 1.8f * glow_amt), 1.0e-4f);
        f.glow_amp = glow_amt * std::exp(-f.age / glow_tau);
    }
    return f;
}

const char* Reactive::TriggerName(int mode)
{
    switch(mode)
    {
    case TRIGGER_PRESS:      return "On press";
    case TRIGGER_RELEASE:    return "On release";
    case TRIGGER_WHILE_HELD: return "While held";
    default:                 return "On press";
    }
}

const char* Reactive::WaveName(int mode)
{
    switch(mode)
    {
    case WAVE_ONCE:      return "Once";
    case WAVE_PULSE_2:   return "2 pulses";
    case WAVE_PULSE_4:   return "4 pulses";
    case WAVE_CONTINUAL: return "Continual";
    default:             return "Once";
    }
}

const char* Reactive::SpreadName(int mode)
{
    switch(mode)
    {
    case SPREAD_SHELL:  return "Shell (3D)";
    case SPREAD_PLANE:  return "Plane (2D)";
    case SPREAD_AXIS:   return "Axis wall";
    case SPREAD_CROSS:  return "Cross walls";
    case SPREAD_TRIAD:  return "Triad (X+Y+Z)";
    default:            return "Shell (3D)";
    }
}

const char* Reactive::SpreadOrientName(int spread, int orient)
{
    orient = std::clamp(orient, 0, SPREAD_ORIENT_COUNT - 1);
    switch(spread)
    {
    case SPREAD_PLANE:
        switch(orient)
        {
        case 0:
            return "XY";
        case 1:
            return "XZ";
        default:
            return "YZ";
        }
    case SPREAD_AXIS:
        switch(orient)
        {
        case 0:
            return "X";
        case 1:
            return "Y";
        default:
            return "Z";
        }
    case SPREAD_CROSS:
        switch(orient)
        {
        case 0:
            return "X + Z";
        case 1:
            return "X + Y";
        default:
            return "Y + Z";
        }
    default:
        return "—";
    }
}

const char* Reactive::LookName(int mode)
{
    switch(mode)
    {
    case LOOK_RING:    return "Ring";
    case LOOK_SOLID:   return "Solid";
    case LOOK_SHOCK:   return "Shock";
    case LOOK_FLASH:   return "Flash";
    case LOOK_DOUBLE:  return "Double ring";
    default:           return "Ring";
    }
}

const char* Reactive::ShapeName(int mode)
{
    switch(mode)
    {
    case SHAPE_SPHERE:     return "Sphere";
    case SHAPE_CUBE:       return "Cube";
    case SHAPE_OCTAHEDRON: return "Octahedron";
    case SHAPE_CYLINDER:   return "Cylinder";
    case SHAPE_TRIANGLE:   return "Triangle";
    case SHAPE_SQUARE:     return "Square";
    case SHAPE_PENTAGON:   return "Pentagon";
    case SHAPE_HEXAGON:    return "Hexagon";
    default:               return "Sphere";
    }
}

uint64_t Reactive::OriginKey(const Vector3D& p)
{
    const auto q = [](float v) -> uint64_t {
        return static_cast<uint64_t>(static_cast<uint32_t>(std::lround(v * 200.0f)));
    };
    return (q(p.x) << 42) ^ (q(p.y) << 21) ^ q(p.z);
}

uint64_t Reactive::PulseKey(uint64_t source_key, const Vector3D& origin)
{
    return source_key != 0 ? source_key : OriginKey(origin);
}

Reactive::Reactive(QWidget* parent)
    : SpatialEffect3D(parent)
{
    SetRainbowMode(true);
    SetSpeed(80);
}

EffectInfo3D Reactive::GetEffectInfo() const
{
    EffectInfo3D info{};
    info.effect_name = "Reactive";
    info.effect_description =
        "A pulse from the key or button you press. Mix Spread, Orientation, Shape, and Look. "
        "Rainbow hues follow distance from the press; Size sets rainbow cycles across Travel. "
        "Colours and Patterns (strip colormap) and the global colour gradient are supported. "
        "Input is used only while running.";
    info.category = "Reactive";
    info.effect_type = SPATIAL_EFFECT_REACTIVE;
    info.is_reversible = false;
    info.supports_random = false;
    info.max_speed = 200;
    info.min_speed = 0;
    info.user_colors = 1;
    info.has_custom_settings = true;
    info.needs_3d_origin = false;
    info.needs_frequency = true;
    info.use_size_parameter = true;
    info.show_speed_control = true;
    info.show_brightness_control = true;
    info.show_frequency_control = true;
    info.show_size_control = true;
    info.show_color_controls = true;
    info.supports_height_bands = true;
    info.supports_strip_colormap = true;
    info.show_thickness_control = true;
    info.show_detail_control = UseEffectStripColormap(); /* only the patterns have detail */
    return info;
}


bool Reactive::SourceEnabled(ReactiveSourceKind kind) const
{
    switch(kind)
    {
    case ReactiveSourceKind::Keyboard:
        return listen_keyboard_;
    case ReactiveSourceKind::Mouse:
        return listen_mouse_;
    case ReactiveSourceKind::Gamepad:
        return listen_gamepad_;
    }
    return false;
}

bool Reactive::ShouldSpawnOnEdge(bool down) const
{
    switch(trigger_mode_)
    {
    case TRIGGER_PRESS:
        return down;
    case TRIGGER_RELEASE:
        return !down;
    case TRIGGER_WHILE_HELD:
        return down;
    default:
        return down;
    }
}

bool Reactive::UsesHeldRepeats() const
{
    if(trigger_mode_ == TRIGGER_RELEASE)
    {
        return false;
    }
    switch(wave_mode_)
    {
    case WAVE_ONCE:
        return false;
    case WAVE_PULSE_2:
    case WAVE_PULSE_4:
    case WAVE_CONTINUAL:
        return true;
    default:
        return false;
    }
}

int Reactive::PulseBudget() const
{
    switch(wave_mode_)
    {
    case WAVE_ONCE:
        return 1;
    case WAVE_PULSE_2:
        return 2;
    case WAVE_PULSE_4:
        return 4;
    case WAVE_CONTINUAL:
        return 0;
    default:
        return 1;
    }
}

float Reactive::RepeatIntervalSec() const
{
    const int deci = std::clamp(repeat_rate_deci_hz_, kMinRepeatDeciHz, kMaxRepeatDeciHz);
    return 10.0f / static_cast<float>(deci);
}

void Reactive::SpawnWave(const Vector3D& origin,
                         float time,
                         float strength,
                         float spread,
                         float spacing,
                         uint64_t source_key,
                         float zone_diag)
{
    // Always append a fully independent pulse snapshot. Never rewrite an in-flight wave.
    WaveImpact wave{};
    wave.origin = origin;
    wave.birth_time = time;
    wave.strength = std::clamp(strength, 0.05f, 1.0f);
    wave.spread = std::max(0.0f, spread);
    wave.spacing = std::max(0.0f, spacing);
    wave.speed01 = GetSpeed01();
    wave.spread_mode = std::clamp(spread_mode_, 0, SPREAD_COUNT - 1);
    wave.spread_orient = std::clamp(spread_orient_, 0, SPREAD_ORIENT_COUNT - 1);
    wave.look_mode = std::clamp(look_mode_, 0, LOOK_COUNT - 1);
    wave.footprint_shape = std::clamp(footprint_shape_, 0, SHAPE_COUNT - 1);
    wave.travel_pct = std::clamp(travel_pct_, 0, 100);
    wave.ring_width_pct = std::clamp(GetBandThickness(), 0, 100);
    wave.accel_pct = std::clamp(accel_pct_, 0, 100);
    wave.distance_fade_pct = std::clamp(distance_fade_pct_, 0, 100);
    wave.press_glow_pct = std::clamp(press_glow_pct_, 0, 100);
    wave.press_glow_deci_sec = std::clamp(press_glow_deci_sec_, 1, 120);
    wave.color_slot = next_color_slot_++;
    if(static_cast<int>(waves_.size()) >= kMaxWaves)
    {
        // Drop the wave nearest finishing — not blindly the oldest FIFO slot —
        // so a spam of new pulses doesn't cancel a still-traveling mid-life shell.
        size_t drop = 0;
        float best_frac = -1.0f;
        for(size_t i = 0; i < waves_.size(); ++i)
        {
            const WaveImpact& w = waves_[i];
            const float age = std::max(0.0f, time - w.birth_time);
            float keep = WaveTravelLifetime(
                w.spacing, w.spread, zone_diag, w.speed01, w.travel_pct, w.look_mode);
            if(w.press_glow_pct > 0)
            {
                keep = std::max(keep, (w.press_glow_deci_sec / 10.0f) * 3.5f);
            }
            const float frac = age / std::max(keep, 1.0e-4f);
            if(frac > best_frac)
            {
                best_frac = frac;
                drop = i;
            }
        }
        waves_.erase(waves_.begin() + static_cast<std::ptrdiff_t>(drop));
    }
    waves_.push_back(wave);
    last_spawn_time_[PulseKey(source_key, origin)] = time;
}

void Reactive::TickWaves(float time, const GridContext3D& grid, std::uint64_t frame_key)
{
    ReactiveInputManager* mgr = ReactiveInputManager::instance();
    if(!mgr || !mgr->isRunning())
    {
        waves_.clear();
        last_spawn_time_.clear();
        spawn_counts_.clear();
        have_tick_time_ = false;
        have_edges_frame_key_ = false;
        return;
    }

    // Only wipe on a real clock rewind (effect restart). Tiny float jitter must not
    // destroy in-flight rings or they look like the pulse "reset" to the center.
    if(have_tick_time_ && time + 0.25f < last_tick_time_)
    {
        waves_.clear();
        last_spawn_time_.clear();
        spawn_counts_.clear();
        have_edges_frame_key_ = false;
    }

    const float zone_diag = std::sqrt(grid.width * grid.width + grid.height * grid.height + grid.depth * grid.depth);
    const std::uint64_t key = frame_key != 0 ? frame_key
        : (static_cast<std::uint64_t>(std::llround(time * 240.0)) | (1ull << 63));
    const bool same_time = have_tick_time_ && std::fabs(time - last_tick_time_) < 1e-5f;
    const bool apply_edges = !have_edges_frame_key_ || last_edges_frame_key_ != key;

    // Apply edges even when time is unchanged (new render frame) so presses are not dropped.
    if(apply_edges)
    {
        last_edges_frame_key_ = key;
        have_edges_frame_key_ = true;

        std::vector<ReactiveOriginEvent> edges;
        mgr->CopyOriginEdgesForFrame(key, edges);
        for(const ReactiveOriginEvent& edge : edges)
        {
            if(!SourceEnabled(edge.kind))
            {
                continue;
            }
            if(ShouldSpawnOnEdge(edge.down))
            {
                const uint64_t pulse_key = PulseKey(edge.source_key, edge.room_position);
                SpawnWave(edge.room_position,
                          time,
                          1.0f,
                          edge.device_spread,
                          edge.led_spacing,
                          edge.source_key,
                          zone_diag);
                if(edge.down)
                {
                    spawn_counts_[pulse_key] = 1;
                }
                else
                {
                    spawn_counts_.erase(pulse_key);
                }
            }
        }
    }

    if(same_time)
    {
        return;
    }
    last_tick_time_ = time;
    have_tick_time_ = true;

    if(UsesHeldRepeats())
    {
        std::vector<ReactiveHeldOrigin> held;
        mgr->CopyHeldOrigins(held);
        std::unordered_set<uint64_t> held_keys;
        const float interval = RepeatIntervalSec();
        const int budget = PulseBudget();
        for(const ReactiveHeldOrigin& h : held)
        {
            if(!SourceEnabled(h.kind))
            {
                continue;
            }
            const uint64_t key_h = PulseKey(h.source_key, h.room_position);
            held_keys.insert(key_h);
            if(budget > 0)
            {
                const std::unordered_map<uint64_t, int>::iterator count_found = spawn_counts_.find(key_h);
                if(count_found != spawn_counts_.end() && count_found->second >= budget)
                {
                    continue;
                }
            }
            const std::unordered_map<uint64_t, float>::iterator found = last_spawn_time_.find(key_h);
            if(found != last_spawn_time_.end() && (time - found->second) < interval)
            {
                continue;
            }
            SpawnWave(h.room_position, time, 0.85f, h.device_spread, h.led_spacing, h.source_key, zone_diag);
            spawn_counts_[key_h] += 1;
        }
        /* Keep per-key state only while that key is held, so no list of pressed keys builds up. */
        for(std::unordered_map<uint64_t, int>::iterator it = spawn_counts_.begin(); it != spawn_counts_.end();)
        {
            it = (held_keys.find(it->first) == held_keys.end()) ? spawn_counts_.erase(it) : std::next(it);
        }
        for(std::unordered_map<uint64_t, float>::iterator it = last_spawn_time_.begin(); it != last_spawn_time_.end();)
        {
            it = (held_keys.find(it->first) == held_keys.end()) ? last_spawn_time_.erase(it) : std::next(it);
        }
    }
    else
    {
        /* Single pulses need no per-key state at all. */
        spawn_counts_.clear();
        last_spawn_time_.clear();
    }

    waves_.erase(std::remove_if(waves_.begin(),
                                waves_.end(),
                                [time, zone_diag](const WaveImpact& w) {
                                    const float age = time - w.birth_time;
                                    if(age < 0.0f)
                                    {
                                        return false;
                                    }
                                    const float life = WaveTravelLifetime(
                                        w.spacing, w.spread, zone_diag, w.speed01, w.travel_pct, w.look_mode);
                                    float keep = life;
                                    if(w.press_glow_pct > 0)
                                    {
                                        keep = std::max(keep, (w.press_glow_deci_sec / 10.0f) * 3.5f);
                                    }
                                    return age > keep;
                                }),
                 waves_.end());
}

void Reactive::PrepareGpuFields(std::uint64_t render_sequence, float time_sec, const GridContext3D& grid)
{
    TickWaves(time_sec, grid, render_sequence);
}

nlohmann::json Reactive::SaveSettings() const
{
    nlohmann::json j = SpatialEffect3D::SaveSettings();
    j["listen_keyboard"] = listen_keyboard_;
    j["listen_mouse"] = listen_mouse_;
    j["listen_gamepad"] = listen_gamepad_;
    j["trigger_mode"] = trigger_mode_;
    j["wave_mode"] = wave_mode_;
    j["repeat_rate_deci_hz"] = repeat_rate_deci_hz_;
    j["spread_mode"] = spread_mode_;
    j["spread_orient"] = spread_orient_;
    j["look_mode"] = look_mode_;
    j["footprint_shape"] = footprint_shape_;
    j["travel_pct"] = travel_pct_;
    j["accel_pct"] = accel_pct_;
    j["distance_fade_pct"] = distance_fade_pct_;
    j["press_glow_pct"] = press_glow_pct_;
    j["press_glow_deci_sec"] = press_glow_deci_sec_;
    return j;
}

void Reactive::LoadSettings(const nlohmann::json& settings)
{
    SpatialEffect3D::LoadSettings(settings);
    ShowCommonControl("detail", UseEffectStripColormap());
    if(settings.contains("listen_keyboard"))
    {
        listen_keyboard_ = settings["listen_keyboard"].get<bool>();
    }
    if(settings.contains("listen_mouse"))
    {
        listen_mouse_ = settings["listen_mouse"].get<bool>();
    }
    if(settings.contains("listen_gamepad"))
    {
        listen_gamepad_ = settings["listen_gamepad"].get<bool>();
    }
    if(settings.contains("trigger_mode"))
    {
        trigger_mode_ = std::clamp(settings["trigger_mode"].get<int>(), 0, TRIGGER_COUNT - 1);
    }
    if(settings.contains("wave_mode"))
    {
        wave_mode_ = std::clamp(settings["wave_mode"].get<int>(), 0, WAVE_COUNT - 1);
    }
    if(settings.contains("repeat_rate_deci_hz"))
    {
        repeat_rate_deci_hz_ = std::clamp(settings["repeat_rate_deci_hz"].get<int>(),
                                          kMinRepeatDeciHz,
                                          kMaxRepeatDeciHz);
    }
    if(settings.contains("spread_mode"))
    {
        spread_mode_ = std::clamp(settings["spread_mode"].get<int>(), 0, SPREAD_COUNT - 1);
    }
    if(settings.contains("spread_orient"))
    {
        spread_orient_ = std::clamp(settings["spread_orient"].get<int>(), 0, SPREAD_ORIENT_COUNT - 1);
    }
    if(settings.contains("look_mode"))
    {
        look_mode_ = std::clamp(settings["look_mode"].get<int>(), 0, LOOK_COUNT - 1);
    }
    if(settings.contains("footprint_shape"))
    {
        footprint_shape_ = std::clamp(settings["footprint_shape"].get<int>(), 0, SHAPE_COUNT - 1);
    }
    if(settings.contains("travel_pct"))
    {
        travel_pct_ = std::clamp(settings["travel_pct"].get<int>(), 0, 100);
    }
    if(settings.contains("accel_pct"))
    {
        accel_pct_ = std::clamp(settings["accel_pct"].get<int>(), 0, 100);
    }
    if(settings.contains("distance_fade_pct"))
    {
        distance_fade_pct_ = std::clamp(settings["distance_fade_pct"].get<int>(), 0, 100);
    }
    if(settings.contains("press_glow_pct"))
    {
        press_glow_pct_ = std::clamp(settings["press_glow_pct"].get<int>(), 0, 100);
    }
    if(settings.contains("press_glow_deci_sec"))
    {
        press_glow_deci_sec_ = std::clamp(settings["press_glow_deci_sec"].get<int>(), 1, 120);
    }
    if(thickness_slider)
    {
        thickness_slider->setValue((int)effect_band_thickness);
    }
    SyncCustomUiFromModel();
}

void RegisterReactiveEngine()
{
    EffectListManager3D::get()->RegisterEffect(
        "Reactive",
        "Reactive",
        "Reactive",
        "",
        "",
        []() { return new Reactive; });
}

bool Reactive::TryFillGpuRoomGridOverlayLayer(GpuRoomGridOverlayLayer& out,
                                              const GridContext3D& grid,
                                              float time_sec)
{
    if(!OverlayLayerAbiOk(out))
    {
        return false; /* caller built against another layout — skip, never overwrite */
    }
    out = GpuRoomGridOverlayLayer{};
    out.kind = GpuRoomGridOverlayLayer::KindReactive;
    FillOverlayVolumeFrame(out, grid);
    out.rainbow = GetRainbowMode();
    FillOverlayPattern(out, time_sec);
    FillOverlayBands(out, time_sec);
    out.reactive_cycles = std::clamp(GetNormalizedSize(), 0.25f, 2.5f);
    out.hue_scroll_deg = GetColorCycleHz() * time_sec * 360.0f;
    out.palette_count = 0;
    for(const RGBColor c : GetColors())
    {
        if(out.palette_count >= GpuRoomGridOverlayLayer::kMaxPalette)
        {
            break;
        }
        const int pi = out.palette_count++;
        out.palette[pi][0] = (float)RGBGetRValue(c) / 255.0f;
        out.palette[pi][1] = (float)RGBGetGValue(c) / 255.0f;
        out.palette[pi][2] = (float)RGBGetBValue(c) / 255.0f;
    }

    const float zone_diag =
        std::sqrt(grid.width * grid.width + grid.height * grid.height + grid.depth * grid.depth);
    /* 4 RGBA32F texels per wave — see reactiveColor() in resources/shaders/layers/reactive.frag. */
    out.data_f32.clear();
    out.data_f32.reserve((size_t)GpuRoomGridOverlayLayer::kMaxReactiveWaves * 16u);
    int rows = 0;
    for(const WaveImpact& w : waves_)
    {
        if(rows >= GpuRoomGridOverlayLayer::kMaxReactiveWaves)
        {
            break;
        }
        const WaveFrame f = ComputeWaveFrame(w.spread, w.spacing, w.birth_time, w.strength, time_sec,
                                             w.speed01, w.look_mode, w.travel_pct, w.ring_width_pct,
                                             w.accel_pct, w.distance_fade_pct, w.press_glow_pct,
                                             w.press_glow_deci_sec, zone_diag);
        if(!f.valid || (!f.active && f.glow_amp <= 0.0f))
        {
            continue;
        }
        const float modes = (float)(std::clamp(w.spread_mode, 0, 9) * 1000 + std::clamp(w.spread_orient, 0, 2) * 100
                                    + std::clamp(w.look_mode, 0, 9) * 10 + std::clamp(w.footprint_shape, 0, 9));
        const float row[16] = {
            w.origin.x, w.origin.y, w.origin.z, modes,
            f.radius, f.sigma, f.expand_inst, f.active ? f.gain : 0.0f,
            f.core_amp, f.core_sigma, f.age, f.glow_amp,
            f.glow_sigma, f.travel, (float)(w.color_slot % 8u) / 8.0f, 1.0f,
        };
        out.data_f32.insert(out.data_f32.end(), row, row + 16);
        ++rows;
    }
    out.data_rows = rows;
    /* Empty wave list is still a valid layer (draws black) so the overlay clears. */
    return true;
}
