// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialEffect3D.h"

#include "StratumBandPanel.h"
#include "Colors.h"
#include "EffectStratumBlend.h"
#include "SpatialKernelColormap.h"
#include "SpatialPatternKernels/SpatialPatternPalettes.h"
#include "StripPatternSurface.h"
#include "gpu/EffectLayer.h"
#include "Geometry3DUtils.h"
#include <cstring>
#include <algorithm>
#include <cmath>

static_assert(GpuRoomGridOverlayLayer::kPatternWidth <= EffectGpu::kRow, "the strip is one row of points");

SpatialEffect3D::SpatialEffect3D(QWidget* parent) : QWidget(parent)
{
}

SpatialEffect3D::~SpatialEffect3D() = default;

void SpatialEffect3D::LoadEffectStripColormapSettings(const nlohmann::json& settings)
{
    effect_strip_cmap_on = false;
    effect_strip_cmap_kernel = 0;
    effect_strip_cmap_rep = 4.0f;
    effect_strip_cmap_unfold = 0;
    effect_strip_cmap_dir = 0.0f;
    effect_strip_cmap_color_from_ = 0;

    StripColormapLoadCanonical(settings,
                               effect_strip_cmap_on,
                               effect_strip_cmap_kernel,
                               effect_strip_cmap_rep,
                               effect_strip_cmap_unfold,
                               effect_strip_cmap_dir,
                               effect_strip_cmap_color_from_);

    SyncEffectStripColormapPanelFromModel();
}

void SpatialEffect3D::SaveEffectStripColormapSettings(nlohmann::json& j) const
{
    StripColormapSaveCanonical(j, effect_strip_cmap_on, effect_strip_cmap_kernel, effect_strip_cmap_rep,
                               effect_strip_cmap_unfold, effect_strip_cmap_dir, effect_strip_cmap_color_from_);
}

void SpatialEffect3D::LoadEffectStratumSettings(const nlohmann::json& settings)
{
    effect_stratum_layout_mode = 0;
    effect_stratum_tuning_ = {};

    EffectStratumBlend::LoadBandTuningJson(settings, effect_stratum_layout_mode, effect_stratum_tuning_);
    SyncEffectStratumPanelFromModel();
}

void SpatialEffect3D::SaveEffectStratumSettings(nlohmann::json& j) const
{
    EffectStratumBlend::SaveBandTuningJson(j, effect_stratum_layout_mode, effect_stratum_tuning_);
}

void SpatialEffect3D::PrepareStripColormapAssist(float time_sec)
{
    if(!UseEffectStripColormap())
    {
        return;
    }

    if(strip_cmap_field_.PictureSize().height() != 1) /* first time */
    {
        strip_cmap_field_.SetBody(SpatialPatternKernelShader(), QStringLiteral("strip patterns"));
        strip_cmap_field_.SetSize(QSize(GpuRoomGridOverlayLayer::kPatternWidth, 1));
    }

    const float freq_norm = std::clamp(0.35f + GetNormalizedFrequency() * 1.2f, 0.25f, 2.5f);
    const float detail_norm = std::clamp(0.35f + GetNormalizedDetail() * 1.2f, 0.25f, 2.5f);
    float phase_eff = 0.0f;
    float time_eff = 0.0f;
    float kernel_rep_eff = 1.0f;
    const float phase01_frame = std::fmod(time_sec * (0.12f + 0.18f * freq_norm) + 1000.0f, 1.0f);
    StripColormapClockScale(freq_norm, detail_norm, GetEffectStripColormapRepeats(),
                            phase01_frame, time_sec, phase_eff, time_eff, kernel_rep_eff);

    if(GetEffectStripColormapUnfold() == (int)StripPatternSurface::UnfoldMode::StaticRoomPlane)
    {
        phase_eff = 0.0f;
        time_eff = 0.0f;
    }

    const float vp[4] = {
        (float)SpatialPatternKernelClamp(GetEffectStripColormapKernel()),
        phase_eff,
        kernel_rep_eff,
        time_eff
    };
    /* While the pattern moves, last frame's strip is close enough. Once it stands still, after a pause
       or a jump, and for a still preview, it has to be this very one; then it is kept. */
    const bool still = std::equal(vp, vp + 4, strip_cmap_params_);
    const float passed = time_sec - strip_cmap_time_;
    strip_cmap_time_ = time_sec;
    if(still && strip_cmap_exact_)
    {
        return;
    }
    std::copy(vp, vp + 4, strip_cmap_params_);
    strip_cmap_exact_ = still || passed <= 0.0f || passed > 0.25f;
    if(!strip_cmap_field_.Prepare(time_sec, vp, 4) || !strip_cmap_field_.Values(&strip_cmap_values_, strip_cmap_exact_))
    {
        strip_cmap_values_.clear();
        strip_cmap_exact_ = false;
    }
}

void SpatialEffect3D::FillOverlayPattern(GpuRoomGridOverlayLayer& out, float time) const
{
    out.pattern_on = false;
    if(!UseEffectStripColormap())
    {
        return;
    }
    constexpr int n = GpuRoomGridOverlayLayer::kPatternWidth;
    if(strip_cmap_values_.size() != (std::size_t)n)
    {
        return;
    }
    std::copy(strip_cmap_values_.begin(), strip_cmap_values_.end(), out.pattern_strip);
    const int kernel = GetEffectStripColormapKernel();
    const float cycle_sec = GetColorCycleSeconds(time);
    out.pattern_color_from = GetEffectStripColormapColorFrom();
    out.pattern_material_rich = GetMaterialRich();
    for(int i = 0; i < n; ++i)
    {
        const float t = (float)i / (float)n;
        RGBColor c;
        if(UseEffectStripColormapEffectColors())
        {
            c = GetRainbowMode() ? GetRainbowColor(t * 360.0f) : GetColorAtPosition(t);
            c = PreviewColorWithHueSat(c, GetColorHueShiftDeg(), GetColorSatMul());
        }
        else
        {
            /* Entry i = palette position i/n (the palette wraps, so never sample 1.0). */
            c = SampleKernelPatternPalette(kernel, t, cycle_sec);
        }
        out.pattern_lut[i][0] = (float)RGBGetRValue(c) / 255.0f;
        out.pattern_lut[i][1] = (float)RGBGetGValue(c) / 255.0f;
        out.pattern_lut[i][2] = (float)RGBGetBValue(c) / 255.0f;
    }
    out.pattern_unfold = GetEffectStripColormapUnfold();
    out.pattern_dir_deg = GetEffectStripColormapDirectionDeg();
    out.pattern_feature = std::max(0.05f, GetNormalizedSize());

    /* EffectPhaseOnly uses one strip position for the whole room. The kernels follow Speed, like every engine. */
    const float freq_norm = std::clamp(0.35f + GetNormalizedFrequency() * 1.2f, 0.25f, 2.5f);
    const float detail_norm = std::clamp(0.35f + GetNormalizedDetail() * 1.2f, 0.25f, 2.5f);
    float phase_eff = 0.0f;
    float time_eff = 0.0f;
    float rep_eff = 1.0f;
    StripColormapClockScale(freq_norm, detail_norm, GetEffectStripColormapRepeats(), 0.0f,
                            GetMotionSeconds(time), phase_eff, time_eff, rep_eff);
    const float phase = phase_eff + time_eff * 0.12f;
    out.pattern_phase_s01 = phase - std::floor(phase);
    out.pattern_on = true;
}

void SpatialEffect3D::FillOverlayBands(GpuRoomGridOverlayLayer& out, float time) const
{
    if(GetStratumLayoutMode() != 1 || !GetEffectInfo().supports_height_bands)
    {
        return;
    }
    constexpr float kAlongRoom = 0.35f * 0.55f;
    constexpr float kScrollHz  = 0.18f * 0.55f;
    constexpr float kSwirlHz   = 0.12f;
    constexpr float kSwirl     = 0.55f;
    const EffectStratumBlend::BandTuningPct& tuning = GetStratumTuning();
    const float seconds = GetMotionSeconds(time); /* still at Speed 0 */
    const float middle_tight = EffectStratumBlend::MiddleBand(1, tuning).tight_mul; /* the look has this one already */
    for(std::size_t b = 0; b < 3; ++b)
    {
        float* const move  = out.own[GpuRoomGridOverlayLayer::kBandSlots + b];
        float* const swirl = out.own[GpuRoomGridOverlayLayer::kBandSlots + 3 + b];
        const int   kind = std::clamp(tuning.motion_kind[b], 0, 6);
        const float rate = std::clamp(tuning.motion_rate[b], 0, 200) * 0.01f;
        /* The colours scroll on their own as well; this is how much faster. */
        float shift = time * GetColorCycleHz() * (tuning.speed[b] * 0.01f - 1.0f);
        if(kind >= 1 && kind <= 3)
        {
            move[kind] = kAlongRoom * rate;
        }
        else if(kind == 4 || kind == 5)
        {
            shift += (kind == 4 ? kScrollHz : -kScrollHz) * rate * seconds;
        }
        else if(kind == 6)
        {
            swirl[0] = kSwirl;
            swirl[1] = std::fmod(seconds * kSwirlHz * rate, 1.0f);
        }
        /* Twice round is where every way of colouring starts over. */
        move[0]  = std::fmod(shift, 2.0f) + tuning.phase_deg[b] / 360.0f;
        swirl[2] = std::clamp(tuning.tight[b] * 0.01f, 0.25f, 4.0f) / middle_tight;
    }
    out.own[GpuRoomGridOverlayLayer::kBandSlots + 6][0] = 1.0f;
}

void SpatialEffect3D::AskLayerAtLights(const GpuRoomGridOverlayLayer& layer, const std::vector<float>& points,
                                       const std::vector<float>& about, int slot)
{
    while((int)layer_lights_.size() <= slot)
    {
        layer_lights_.push_back(std::make_unique<EffectLayer::Lights>());
    }
    layer_lights_[(std::size_t)slot]->Ask(layer, points, about);
}

QByteArray SpatialEffect3D::TakeLayerAtLights(int slot)
{
    return slot < (int)layer_lights_.size() ? layer_lights_[(std::size_t)slot]->Take() : QByteArray();
}

/** How far round itself a light looks: half way to the next one. 0: just where it is. */
static float ReachOfLight(const ControllerTransform* device, float longest)
{
    constexpr float kMost  = 0.1f; /* of the longest side; a single light stands for this much */
    constexpr float kLeast = 0.015f;
    if(!device)
    {
        return 0.0f;
    }
    const float reach = device->light_gap > 0.0f ? std::min(device->light_gap * 0.5f, longest * kMost) : longest * kMost;
    return reach < longest * kLeast ? 0.0f : reach;
}

void SpatialEffect3D::AskLights(const LightSet& set, float time, const GridContext3D& grid, bool canvas)
{
    std::vector<std::size_t>& samples = light_samples_[canvas ? 1 : 0];
    samples.clear();
    GpuRoomGridOverlayLayer layer;
    if(FillLightsLayer(layer, grid, time))
    {
        layer.brightness = 1.0f; /* PostProcessColorGrid sees to it */
        const std::vector<float> about = DescribeLights(set, grid, time);
        if(!UseLightsGrid() || !about.empty())
        {
            AskLayerAtLights(layer, set.points, about, canvas ? 1 : 0);
            return;
        }
        /* A light shows what is round it too, so that nothing slips between lights far apart. */
        const float low[3]  = {grid.min_x, grid.min_y, grid.min_z};
        const float high[3] = {grid.max_x, grid.max_y, grid.max_z};
        const float longest = grid.Longest();
        std::vector<float> points;
        for(std::size_t i = 0; i < set.lights.size(); ++i)
        {
            const float* const at = &set.points[i * 3u];
            const float reach = ReachOfLight(set.lights[i].device, longest);
            samples.push_back(points.size() / 3u);
            points.insert(points.end(), at, at + 3);
            for(int side = 0; side < 6 && reach > 0.0f; ++side)
            {
                const int axis = side / 2;
                const float moved = at[axis] + (side % 2 ? reach : -reach);
                points.insert(points.end(), at, at + 3);
                points[points.size() - 3u + (std::size_t)axis] =
                    std::max(std::min(moved, std::max(high[axis], at[axis])), std::min(low[axis], at[axis]));
            }
        }
        samples.push_back(points.size() / 3u);
        AskLayerAtLights(layer, points, {}, canvas ? 1 : 0);
    }
}

/** What a light shows of `count` RGBA samples, its own place first: as bright as all of them together, in its own
 *  colour. Mixing the colours too would turn a rainbow grey. */
static void MixSamples(const uchar* samples, std::size_t count, float* rgb)
{
    float mean[3] = {};
    for(int c = 0; c < 3; ++c)
    {
        for(std::size_t k = 0; k < count; ++k)
        {
            const float value = samples[k * 4u + (std::size_t)c];
            mean[c] += value * value; /* of light, not of its numbers: a small bright thing still shows */
        }
        mean[c] = std::sqrt(mean[c] / (float)count);
    }
    const float level = std::max({mean[0], mean[1], mean[2]});
    const float own   = std::max({samples[0], samples[1], samples[2]});
    /* The darker its own place, the more the colour comes from round it. */
    const float keep  = level > 0.0f ? std::min(1.0f, own / level) : 0.0f;
    for(int c = 0; c < 3; ++c)
    {
        const float mine = own > 0.0f ? samples[c] * level / own : 0.0f;
        rgb[c] = mean[c] + (mine - mean[c]) * keep;
    }
}

std::vector<RGBColor> SpatialEffect3D::TakeLights(const LightSet& set, bool canvas)
{
    std::vector<float> rgb(set.lights.size() * 3u, 0.0f);
    const QByteArray rgba = TakeLayerAtLights(canvas ? 1 : 0);
    const std::vector<std::size_t>& samples = light_samples_[canvas ? 1 : 0];
    if(samples.size() == set.lights.size() + 1u && rgba.size() == (qsizetype)samples.back() * 4)
    {
        const uchar* const from = reinterpret_cast<const uchar*>(rgba.constData());
        for(std::size_t light = 0; light < set.lights.size(); ++light)
        {
            MixSamples(from + samples[light] * 4u, samples[light + 1u] - samples[light], &rgb[light * 3u]);
        }
    }
    else if(samples.empty() && rgba.size() == (qsizetype)set.lights.size() * 4)
    {
        const uchar* from = reinterpret_cast<const uchar*>(rgba.constData());
        for(std::size_t i = 0; i < rgb.size(); i += 3u, from += 4)
        {
            rgb[i]      = from[0];
            rgb[i + 1u] = from[1];
            rgb[i + 2u] = from[2];
        }
    }
    /* Half way up the slider is a quick 1/8 s, the top a slow 1/2 s. */
    const float amount = std::min(100u, GetSmoothing()) / 100.0f;
    return light_smoothing_[canvas ? 1 : 0].Next(rgb, 500.0f * amount * amount);
}

void SpatialEffect3D::FillOverlayVolumeFrame(GpuRoomGridOverlayLayer& out, const GridContext3D& grid)
{
    out.brightness = (float)GetBrightness() / 100.0f;
    out.volume_tools = effect_volume_tools_unlocked;
    out.volume_shape = effect_volume_tools_unlocked ? effect_volume_shape : (int)VOLUME_SHAPE_BOX;
    out.shear_xy = effect_shear_xy;
    out.shear_xz = effect_shear_xz;
    out.shear_yz = effect_shear_yz;

    const Vector3D origin = GetEffectOriginGrid(grid);
    out.origin[0] = origin.x;
    out.origin[1] = origin.y;
    out.origin[2] = origin.z;
    out.room_min[0] = grid.min_x;
    out.room_min[1] = grid.min_y;
    out.room_min[2] = grid.min_z;
    out.room_max[0] = grid.max_x;
    out.room_max[1] = grid.max_y;
    out.room_max[2] = grid.max_z;

    float hx = 1.0f, hy = 1.0f, hz = 1.0f;
    GetVolumeHalfExtents(grid, hx, hy, hz);
    out.half_ext[0] = hx;
    out.half_ext[1] = hy;
    out.half_ext[2] = hz;

    Rotation3D rot;
    rot.x = effect_rotation_pitch;
    rot.y = effect_rotation_yaw;
    rot.z = effect_rotation_roll;
    float m[9];
    Geometry3D::ComputeRotationMatrix(rot, m);
    /* Row-major R memcpy'd into QMatrix3x3.data() yields GLSL R^T * v (VolumeWorldDeltaToLocal). */
    std::memcpy(out.rot_inv, m, sizeof(m));
}
