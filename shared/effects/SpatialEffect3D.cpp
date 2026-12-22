// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialEffect3D.h"
#include "SpatialShaderCatalog.h"

#include "StripKernelColormapPanel.h"
#include "StratumBandPanel.h"
#include "Colors.h"
#include "EffectStratumBlend.h"
#include "SpatialKernelColormap.h"
#include "PluginLog.h"
#include "StripPatternSurface.h"
#include "GpuRoomGridOverlay.h"
#include "SpatialOffscreenGlPool.h"
#include "Geometry3DUtils.h"
#include <cstring>
#include <algorithm>
#include <cmath>
#include <cstdint>

static_assert(GpuRoomGridOverlayLayer::kPatternWidth <= SpatialStripFieldEngine::kMaxWidth,
              "pattern atlas width must fit SpatialStripFieldEngine");

SpatialEffect3D::SpatialEffect3D(QWidget* parent) : QWidget(parent)
{
    effect_speed = 0;
    effect_brightness = 100;
    effect_frequency = 0;
    effect_detail = 0;
    effect_size = 100;
    effect_scale = 100;
    scale_inverted = false;
    effect_bounds_mode = (int)BOUNDS_MODE_GLOBAL;
    effect_fps = 30;
    rainbow_mode = false;
    color_source_ = ColorSourceCustom;
    material_rich_ = 1;
    color_hue_shift_deg_ = 0.0f;
    color_sat_mul_ = 1.0f;
    spatial_mapping_mode = SpatialMappingMode::Off;
    compass_layer_spin_preset = 2;
    rainbow_progress = 0.0f;

    effect_sampler_influence_centi = 100;
    effect_sampler_compass_north_offset_deg = 0;
    effect_compass_discrete_zones = false;

    effect_rotation_yaw = 0.0f;
    effect_rotation_pitch = 0.0f;
    effect_rotation_roll = 0.0f;
    effect_axis_scale_rotation_yaw = 0.0f;
    effect_axis_scale_rotation_pitch = 0.0f;
    effect_axis_scale_rotation_roll = 0.0f;

    /* Default room-fixed hub. Mapped lights (LED_CENTROID) = centre of controllers. */
    reference_mode = REF_MODE_ROOM_CENTER;
    global_reference_point = {0.0f, 0.0f, 0.0f};
    custom_reference_point = {0.0f, 0.0f, 0.0f};
    use_custom_reference = false;

    colors.push_back(COLOR_RED);
    colors.push_back(COLOR_BLUE);

    effect_controls_group = nullptr;
    custom_effect_settings_host = nullptr;
    speed_slider = nullptr;
    brightness_slider = nullptr;
    frequency_slider = nullptr;
    detail_slider = nullptr;
    size_slider = nullptr;
    fps_slider = nullptr;
    speed_label = nullptr;
    brightness_label = nullptr;
    frequency_label = nullptr;
    detail_label = nullptr;
    size_label = nullptr;
    fps_label = nullptr;

    color_controls_group = nullptr;
    color_pattern_settings_host = nullptr;
    band_modulation_settings_host = nullptr;
    color_source_combo = nullptr;
    color_style_combo = nullptr;
    reset_look_button = nullptr;
    color_hue_row_ = nullptr;
    color_sat_row_ = nullptr;
    colour_block_widget_ = nullptr;
    colour_section_caption_ = nullptr;
    color_buttons_widget = nullptr;
    color_buttons_layout = nullptr;
    hue_palette_widget_ = nullptr;
    hue_palette_layout_ = nullptr;
    add_color_button = nullptr;
    remove_color_button = nullptr;
    hue_palette_buttons_.clear();

    intensity_slider = nullptr;
    intensity_label = nullptr;
    sharpness_slider = nullptr;
    sharpness_label = nullptr;
    smoothing_slider = nullptr;
    smoothing_label = nullptr;
    sampling_resolution_slider = nullptr;
    sampling_resolution_label = nullptr;
    effect_intensity = 100;
    effect_sharpness = 0;
    effect_smoothing = 0;
    effect_sampling_resolution = 100;
    effect_edge_profile = 2;
    effect_edge_thickness = 50;
    effect_glow_level = 15;

    effect_scale_x = 100;
    effect_scale_y = 100;
    effect_scale_z = 100;

    effect_path_axis = 1;
    effect_plane = 1;
    effect_surface_mask = SURF_ALL;
    effect_offset_x = 0;
    effect_offset_y = 0;
    effect_offset_z = 0;

    surfaces_group = nullptr;
    surfaces_section = nullptr;
    output_shaping_section = nullptr;
    colors_patterns_section = nullptr;
    band_modulation_section = nullptr;
    effect_specific_section = nullptr;
    effect_advanced_section = nullptr;
    path_axis_combo = nullptr;
    plane_combo = nullptr;
}

SpatialEffect3D::~SpatialEffect3D()
{
    if(SpatialOffscreenGlPool::hostContextReady())
    {
        SpatialOffscreenGlPool::Session gl;
        if(gl)
        {
            pattern_overlay_handoff_.destroy();
        }
    }
}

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
    bool on = effect_strip_cmap_on;
    int kern = effect_strip_cmap_kernel;
    float rep = effect_strip_cmap_rep;
    int unfold = effect_strip_cmap_unfold;
    float dir = effect_strip_cmap_dir;
    int color_from = effect_strip_cmap_color_from_;
    if(effect_strip_cmap_panel)
    {
        on = effect_strip_cmap_panel->useStripColormap();
        kern = effect_strip_cmap_panel->kernelId();
        rep = effect_strip_cmap_panel->kernelRepeats();
        unfold = effect_strip_cmap_panel->unfoldMode();
        dir = effect_strip_cmap_panel->directionDeg();
        color_from = effect_strip_cmap_panel->colorFrom();
    }
    StripColormapSaveCanonical(j, on, kern, rep, unfold, dir, color_from);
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
    int mode = effect_stratum_layout_mode;
    EffectStratumBlend::BandTuningPct tuning = effect_stratum_tuning_;
    if(effect_stratum_panel)
    {
        mode = effect_stratum_panel->layoutMode();
        tuning = effect_stratum_panel->tuning();
    }
    EffectStratumBlend::SaveBandTuningJson(j, mode, tuning);
}

void SpatialEffect3D::PrepareStripColormapAssist(std::uint64_t render_sequence, float time_sec)
{
    if(!UseEffectStripColormap())
    {
        return;
    }

    if(!strip_cmap_body_ready_)
    {
        strip_cmap_assist_.setFragmentBody(SpatialPatternKernelShader());
        strip_cmap_assist_.setWidth(GpuRoomGridOverlayLayer::kPatternWidth);
        strip_cmap_body_ready_ = true;
    }

    const float freq_norm = std::clamp(0.35f + GetNormalizedFrequency() * 1.2f, 0.25f, 2.5f);
    const float detail_norm = std::clamp(0.35f + GetNormalizedDetail() * 1.2f, 0.25f, 2.5f);
    float phase_eff = 0.0f;
    float time_eff = 0.0f;
    float kernel_rep_eff = 1.0f;
    /* Frame clock — per-LED phase still drives unfold s01 in SampleEffectStripColormap01. */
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
    if(!strip_cmap_assist_.prepare(render_sequence, time_sec, vp, 4))
    {
        static bool logged_once = false;
        if(!logged_once)
        {
            logged_once = true;
            const QString err = strip_cmap_assist_.lastError();
            const QByteArray err_bytes = err.isEmpty() ? QByteArray("ensureReady failed") : err.toUtf8();
            LOG_WARNING("[OpenRGB3DSpatialPlugin] Strip colormap assist unavailable: %s",
                        err_bytes.constData());
        }
    }
}

float SpatialEffect3D::SampleEffectStripColormap01(float kernel_rep,
                                                   int unfold_mode,
                                                   float dir_deg,
                                                   float phase01,
                                                   float time_sec,
                                                   const GridContext3D& grid,
                                                   float feature_size,
                                                   const Vector3D& origin,
                                                   const Vector3D& rot) const
{
    if(!UseEffectStripColormap())
    {
        return 0.0f;
    }

    const float freq_norm = std::clamp(0.35f + GetNormalizedFrequency() * 1.2f, 0.25f, 2.5f);
    const float detail_norm = std::clamp(0.35f + GetNormalizedDetail() * 1.2f, 0.25f, 2.5f);
    float phase_eff = 0.0f;
    float time_eff = 0.0f;
    [[maybe_unused]] float kernel_rep_eff = 1.0f;
    /* Kernel motion follows Speed like every other engine (Speed-scaled seconds). */
    StripColormapClockScale(freq_norm, detail_norm, kernel_rep, phase01, GetMotionSeconds(time_sec),
                            phase_eff, time_eff, kernel_rep_eff);

    /* Same box as SampleVolumeLocalUv01 (Scale, per-axis Effect scale, rotation via rot). */
    float hx = 1.0f, hy = 1.0f, hz = 1.0f;
    GetVolumeHalfExtents(grid, hx, hy, hz);
    float lx = 0.0f, ly = 0.0f, lz = 0.0f;
    StripColormapLocalAxes(hx, hy, hz, feature_size, origin, rot, lx, ly, lz);

    float phase_use = phase_eff;
    float time_use = time_eff;
    const float s01 = StripColormapComputeS01(unfold_mode, dir_deg, phase_eff, time_eff,
                                              lx, ly, lz, phase_use, time_use);

    /* Fail closed: strip kernels are GPU-only (shared pool). No CPU sine dual. */
    return std::clamp(strip_cmap_assist_.sample01(s01), 0.0f, 1.0f);
}

RGBColor SpatialEffect3D::ResolveEffectStripKernelColor(int kernel_id, float palette01, float time) const
{
    /* Animated palettes scroll hue over time; that is a colour cycle, so Frequency drives it. */
    return ResolveStripKernelFinalColor(kernel_id, palette01, GetColorCycleSeconds(time));
}

RGBColor SpatialEffect3D::ResolvePatternColor(float time,
                                              const GridContext3D& grid,
                                              const Vector3D& origin,
                                              const Vector3D& rotated_pos) const
{
    /* Strip sample is encoded kernel k as (k+1)/2 — pattern motion / shade. */
    const float k01 = SampleEffectStripColormap01(GetEffectStripColormapRepeats(),
                                                  GetEffectStripColormapUnfold(),
                                                  GetEffectStripColormapDirectionDeg(),
                                                  0.0f,
                                                  time,
                                                  grid,
                                                  GetNormalizedSize(),
                                                  origin,
                                                  rotated_pos);

    if(!UseEffectStripColormapEffectColors())
    {
        /* Color from Pattern: kernel palette at k (legacy behaviour). */
        return ResolveEffectStripKernelColor(GetEffectStripColormapKernel(), k01, time);
    }

    /* Color from Effect: Look/Custom/Rainbow at spatial strip position, Hue/Sat, Flat/Rich. */
    const float freq_norm = std::clamp(0.35f + GetNormalizedFrequency() * 1.2f, 0.25f, 2.5f);
    const float detail_norm = std::clamp(0.35f + GetNormalizedDetail() * 1.2f, 0.25f, 2.5f);
    float phase_eff = 0.0f;
    float time_eff = 0.0f;
    float kernel_rep_eff = 1.0f;
    StripColormapClockScale(freq_norm, detail_norm, GetEffectStripColormapRepeats(), 0.0f,
                            GetMotionSeconds(time), phase_eff, time_eff, kernel_rep_eff);
    float hx = 1.0f, hy = 1.0f, hz = 1.0f;
    GetVolumeHalfExtents(grid, hx, hy, hz);
    float lx = 0.0f, ly = 0.0f, lz = 0.0f;
    StripColormapLocalAxes(hx, hy, hz, GetNormalizedSize(), origin, rotated_pos, lx, ly, lz);
    float phase_use = phase_eff;
    float time_use = time_eff;
    const float s01 = StripColormapComputeS01(GetEffectStripColormapUnfold(),
                                              GetEffectStripColormapDirectionDeg(),
                                              phase_eff, time_eff, lx, ly, lz,
                                              phase_use, time_use);

    RGBColor base = GetRainbowMode() ? GetRainbowColor(s01 * 360.0f) : GetColorAtPosition(s01);
    base = PreviewColorWithHueSat(base, GetColorHueShiftDeg(), GetColorSatMul());

    const float shade = std::clamp(k01, 0.0f, 1.0f);
    auto lerpf = [](float a, float b, float t) { return a + (b - a) * t; };
    int r = (int)RGBGetRValue(base);
    int g = (int)RGBGetGValue(base);
    int b = (int)RGBGetBValue(base);
    if(GetMaterialRich() == 0)
    {
        /* Flat: colour × intensity from kernel. */
        const float lum = lerpf(0.12f, 1.0f, shade);
        r = (int)std::lround(std::clamp((float)r * lum, 0.0f, 255.0f));
        g = (int)std::lround(std::clamp((float)g * lum, 0.0f, 255.0f));
        b = (int)std::lround(std::clamp((float)b * lum, 0.0f, 255.0f));
    }
    else
    {
        /* Rich: same-hue shade/lift from kernel (no white wash). */
        const float lum = lerpf(0.38f, 1.0f, std::pow(shade, 0.72f));
        const float tip = lerpf(1.0f, 1.28f, shade * 0.35f);
        r = (int)std::lround(std::clamp((float)r * lum * tip, 0.0f, 255.0f));
        g = (int)std::lround(std::clamp((float)g * lum * tip, 0.0f, 255.0f));
        b = (int)std::lround(std::clamp((float)b * lum * tip, 0.0f, 255.0f));
    }
    return ToRGBColor(r, g, b);
}

void SpatialEffect3D::FillOverlayPattern(GpuRoomGridOverlayLayer& out, float time) const
{
    out.pattern_on = false;
    out.pattern_pool_src_tex = 0;
    if(!UseEffectStripColormap())
    {
        return;
    }
    constexpr int n = GpuRoomGridOverlayLayer::kPatternWidth;
    if(!strip_cmap_assist_.copyStrip01(out.pattern_strip, n))
    {
        return;
    }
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
            c = ResolveStripKernelFinalColor(kernel, t, cycle_sec);
        }
        out.pattern_lut[i][0] = (float)RGBGetRValue(c) / 255.0f;
        out.pattern_lut[i][1] = (float)RGBGetGValue(c) / 255.0f;
        out.pattern_lut[i][2] = (float)RGBGetBValue(c) / 255.0f;
    }
    out.pattern_unfold = GetEffectStripColormapUnfold();
    out.pattern_dir_deg = GetEffectStripColormapDirectionDeg();
    out.pattern_feature = std::max(0.05f, GetNormalizedSize());

    /* EffectPhaseOnly uses one strip position for the whole room: same clock and formula as
       SampleEffectStripColormap01 (phase 0, Speed-scaled seconds). */
    const float freq_norm = std::clamp(0.35f + GetNormalizedFrequency() * 1.2f, 0.25f, 2.5f);
    const float detail_norm = std::clamp(0.35f + GetNormalizedDetail() * 1.2f, 0.25f, 2.5f);
    float phase_eff = 0.0f;
    float time_eff = 0.0f;
    float rep_eff = 1.0f;
    StripColormapClockScale(freq_norm, detail_norm, GetEffectStripColormapRepeats(), 0.0f,
                            GetMotionSeconds(time), phase_eff, time_eff, rep_eff);
    float phase_use = 0.0f;
    float time_use = 0.0f;
    out.pattern_phase_s01 = StripColormapComputeS01((int)StripPatternSurface::UnfoldMode::EffectPhaseOnly, 0.0f,
                                                    phase_eff, time_eff, 0.0f, 0.0f, 0.0f, phase_use, time_use);

    /* Pool warm → durable handoff only (fail closed). Pool cold → viewport uploads floats. */
    if(SpatialOffscreenGlPool::hostContextReady())
    {
        SpatialOffscreenGlPool::Session gl;
        if(!gl)
        {
            return;
        }
        std::vector<float> texels((size_t)n * 2u * 4u, 0.0f);
        for(int x = 0; x < n; ++x)
        {
            texels[(size_t)x * 4u] = out.pattern_strip[x];
            float* pal = &texels[((size_t)n + (size_t)x) * 4u];
            pal[0] = out.pattern_lut[x][0];
            pal[1] = out.pattern_lut[x][1];
            pal[2] = out.pattern_lut[x][2];
            pal[3] = 1.0f;
        }
        pattern_overlay_handoff_.releaseDeferred();
        if(!pattern_overlay_handoff_.publishFromRgba32f(texels.data(), n, 2))
        {
            return;
        }
        out.pattern_pool_src_tex = pattern_overlay_handoff_.textureId();
    }
    out.pattern_on = true;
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
