// SPDX-License-Identifier: GPL-2.0-or-later

#include "FolderVolumeEffect.h"
#include "ShaderErrorLabel.h"
#include "SpatialShaderCatalog.h"
#include "SpatialPatternKernels/SpatialPatternKernels.h"
#include "AudioReactiveCommon.h"
#include "AudioReactiveUi.h"
#include "AudioInputManager.h"
#include "GpuRoomGridOverlay.h"

#include <QCheckBox>
#include <QDateTime>
#include <QImage>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <vector>

FolderVolumeEffect::FolderVolumeEffect(FolderVolumeSpec spec, QWidget* parent)
    : SpatialEffect3D(parent)
    , spec_(std::move(spec))
{
    pattern_index = spec_.pattern_index_default;
    SpatialEffect3D::SetSpeed((unsigned int)spec_.speed);
    SetEffectBoundsMode(BOUNDS_MODE_LIGHTS);
    combo_values.resize(spec_.combos.size());
    for(size_t i = 0; i < spec_.combos.size(); ++i)
    {
        combo_values[i] = spec_.combos[i].value;
    }
    slider_values.resize(spec_.sliders.size());
    for(size_t i = 0; i < spec_.sliders.size(); ++i)
    {
        slider_values[i] = spec_.sliders[i].value;
    }
    if(!spec_.colors.empty())
    {
        SetLookColors(spec_.colors);
        if(GetColors().size() <= 2)
        {
            SetColors(spec_.colors);
        }
    }
    if(spec_.rainbow)
    {
        SetColorSource(ColorSourceRainbow);
    }
    else if(!spec_.colors.empty())
    {
        SetColorSource(ColorSourceLook);
    }
    SetMaterialRich(1); /* Rich default; Flat stays one click away */
    if(spec_.effect_instances > 0)
    {
        effect_instance_count = spec_.effect_instances;
    }
    if(spec_.uses_media)
    {
        gif_frame_timer = new QTimer(this);
        gif_frame_timer->setTimerType(Qt::PreciseTimer);
        connect(gif_frame_timer, &QTimer::timeout, this, &FolderVolumeEffect::OnGifFrameTimerTimeout);
    }
    if(spec_.uses_audio)
    {
        audio_settings = AudioReactiveDefaults(spec_.audio_preset);
    }
    volume_field_.SetParticles(spec_.particles);
    LoadLook();
    if(spec_.resolution > 0)
    {
        volume_field_.SetEdge(spec_.resolution);
    }
}

void FolderVolumeEffect::LoadLook()
{
    const QString shader_id = QString::fromStdString(spec_.shader_override.empty() ? spec_.shader_id : spec_.shader_override);
    QString body = SpatialShaderCatalog::LoadEffectShader(shader_id);
    if(spec_.pattern_from_kernels)
    {
        body.prepend(SpatialPatternKernelShader(pattern_index));
        SetLookColors(SpatialPatternKernelColors(pattern_index));
    }
    volume_field_.SetBody(body, shader_id);
}

FolderVolumeEffect::~FolderVolumeEffect()
{
    ClearMovie();
}

EffectInfo3D FolderVolumeEffect::GetEffectInfo() const
{
    EffectInfo3D info{};
    info.effect_name = spec_.ui_name.c_str();
    info.category = spec_.category.c_str();
    info.show_speed_control = spec_.show_speed;
    info.show_brightness_control = spec_.show_brightness;
    info.show_frequency_control = spec_.show_frequency;
    info.show_detail_control = spec_.show_detail;
    info.show_size_control = spec_.show_size;
    info.show_fps_control = spec_.show_fps;
    info.show_color_controls = spec_.show_color;
    info.show_surface_control = spec_.show_surface;
    info.show_path_axis_control = spec_.show_path;
    info.show_thickness_control = spec_.show_thickness;
    info.show_edge_fade_control = spec_.show_edge;
    info.show_count_control = spec_.show_count;
    info.show_plane_control = spec_.show_plane;
    /* These have a Layout of their own. */
    info.show_room_layout_control = !spec_.uses_media
                                    && std::none_of(spec_.combos.begin(), spec_.combos.end(), [](const FolderVolumeSpec::Combo& combo) {
                                           return QString::fromStdString(combo.key).endsWith(QStringLiteral("_layout"));
                                       });
    info.supports_height_bands = spec_.height_bands;
    return info;
}

bool FolderVolumeEffect::HasPulses() const
{
    return spec_.audio_preset == "beat" || spec_.audio_preset == "low_punch";
}

int FolderVolumeEffect::FinishMode() const
{
    if(spec_.finish_rgb || (spec_.finish_surface && ComboIndex("style") > 0 && GetColorSource() == ColorSourceLook))
    {
        return GpuRoomGridOverlayLayer::FinishRgb; /* the look paints its own colours */
    }
    if(spec_.finish_light)
    {
        return GpuRoomGridOverlayLayer::FinishLight;
    }
    if(spec_.finish_surface)
    {
        return GpuRoomGridOverlayLayer::FinishSurface;
    }
    if(spec_.finish_hex && spec_.finish_atlas)
    {
        return GpuRoomGridOverlayLayer::FinishHexAtlas;
    }
    if(spec_.finish_hex)
    {
        return GetRainbowMode() ? GpuRoomGridOverlayLayer::FinishHex : GpuRoomGridOverlayLayer::FinishHexPalette;
    }
    if(spec_.finish_audio)
    {
        return GpuRoomGridOverlayLayer::FinishAudio;
    }
    return GetRainbowMode() || GetFinishPaletteColors().empty() ? GpuRoomGridOverlayLayer::FinishScalarRainbow
                                                                : GpuRoomGridOverlayLayer::FinishScalarPalette;
}

/** All of the layer but the look itself: that is a picture for the room grid, and a shader for the lights. */
void FolderVolumeEffect::FillLook(GpuRoomGridOverlayLayer& out, const GridContext3D& grid, float time_sec)
{
    out = GpuRoomGridOverlayLayer{};
    out.kind = GpuRoomGridOverlayLayer::KindVolumeAtlas;
    FillOverlayVolumeFrame(out, grid);
    FillOverlayPattern(out);
    FillOverlayBands(out, time_sec);
    out.place = spec_.sample_room ? GpuRoomGridOverlayLayer::PlaceRoomInBox : GpuRoomGridOverlayLayer::PlaceBox;
    out.hue_scroll_deg = time_sec * GetColorCycleHz() * 360.0f;
    out.rainbow = GetRainbowMode();
    out.material_rich = GetMaterialRich();
    out.hue_shift_deg = GetColorHueShiftDeg();
    out.sat_mul = GetColorSatMul();
    out.depth_shade = spec_.finish_depth;
    out.finish_mode = FinishMode();

    std::vector<RGBColor> cols = GetFinishPaletteColors();
    const int stops = (int)cols.size();
    if(GetMaterialRich() != 0 && GetColorSource() == ColorSourceCustom)
    {
        EnrichPaletteForRich(cols, 6);
    }
    for(size_t i = 0; i < cols.size() && out.palette_count < GpuRoomGridOverlayLayer::kMaxPalette; ++i)
    {
        const RGBColor c = cols[i];
        const int pi = out.palette_count++;
        out.palette[pi][0] = (float)RGBGetRValue(c) / 255.0f;
        out.palette[pi][1] = (float)RGBGetGValue(c) / 255.0f;
        out.palette[pi][2] = (float)RGBGetBValue(c) / 255.0f;
    }

    /* The rest is in u_own, see layers/volume.frag. */
    out.own[0][0] = spec_.show_edge ? std::clamp(GetEdgeFade() / 100.0f, 0.0f, 1.0f) : 0.0f;
    if(spec_.finish_audio)
    {
        FillPulseColors(out, std::min(stops, GpuRoomGridOverlayLayer::kMaxPalette));
    }
}

/** Where on the colours a beat or a note is; `stops` 0 is the rainbow. There and back again, without jumps
 *  for a beat that is between two. */
static float StopPosition(float beat, int stops)
{
    if(stops == 0)
    {
        return std::fmod(beat / 12.0f, 1.0f);
    }
    if(stops == 1)
    {
        return 0.0f;
    }
    const float turn = std::fmod(beat / (float)(stops - 1), 2.0f);
    return turn > 1.0f ? 2.0f - turn : turn;
}

/** "Pulse colour": what picks the colour (pulseColor in layers/volume.frag). */
void FolderVolumeEffect::FillPulseColors(GpuRoomGridOverlayLayer& out, int stops) const
{
    enum From
    {
        FromLook = 0,      /* along the shape */
        FromSparkle = 1,   /* along the shape, sparkles */
        FromOne = 2,       /* the same everywhere */
        FromPulse = 3,     /* each pulse its own */
        FromNote = 4,      /* each note its own */
        FromAlongPulse = 5,
        FromNoteHue = 6    /* the hue of the note */
    };
    const AudioPulseColorMode mode = audio_settings.pulse_color_mode;
    const bool sparkle = spec_.audio_preset == "high_sparkle";
    const bool pulses  = HasPulses();
    float spots[12] = {};
    From  from      = sparkle ? FromSparkle : pulses ? FromAlongPulse : FromLook;
    bool  hues      = false;
    if(mode == AudioPulseColorMode::Uniform)
    {
        from = FromOne;
    }
    else if(mode == AudioPulseColorMode::PerBeatCycle && sparkle)
    {
        from = FromNote;
        for(int i = 0; i < 12; ++i)
        {
            spots[i] = StopPosition((float)i, stops);
        }
    }
    else if(mode == AudioPulseColorMode::PerBeatCycle && pulses)
    {
        from = FromPulse;
        for(int i = 0; i < kPulses; ++i)
        {
            spots[i] = StopPosition((float)audio_packed_color_slots[i], stops);
        }
    }
    else if(mode == AudioPulseColorMode::PerBeatCycle)
    {
        from = FromOne;
        spots[0] = StopPosition(audio_beat_color, stops);
    }
    else if(mode == AudioPulseColorMode::FollowNotes && !GetRainbowMode())
    {
        from = sparkle ? FromNoteHue : FromOne;
        /* The note is a hue, or a place in the user's own colours. */
        hues = GetColorSource() != ColorSourceCustom;
        spots[0] = hues ? audio_note_hue : 1.0f - std::fabs(2.0f * audio_note_hue - 1.0f);
    }
    const bool classic = audio_settings.beat_wave_mode == AudioBeatWaveMode::ClassicWave;
    out.own[0][1] = (float)from;
    out.own[0][2] = !pulses ? 1.0f : classic ? 1.45f : 1.22f;
    out.own[0][3] = hues ? 1.0f : 0.0f;
    std::copy(spots, spots + 12, &out.own[1][0]);
}

bool FolderVolumeEffect::TryFillGpuRoomGridOverlayLayer(GpuRoomGridOverlayLayer& out,
                                                        const GridContext3D& grid,
                                                        float time_sec)
{
    /* A preview is drawn once, so it needs this very picture. */
    const QByteArray atlas = volume_field_.Picture(grid.IsPreview());
    if(atlas.isEmpty())
    {
        return false;
    }
    FillLook(out, grid, time_sec);
    out.atlas_rgba.assign(atlas.cbegin(), atlas.cend());
    out.atlas_n = volume_field_.PictureSize().width();
    return true;
}

bool FolderVolumeEffect::FillLightsLayer(GpuRoomGridOverlayLayer& out, const GridContext3D& grid, float time_sec)
{
    const std::shared_ptr<EffectGpu::Job> look =
        volume_field_.AtPoints(spec_.sample_room ? RoomPlace(grid) : VolumePlace(grid));
    if(!look)
    {
        return false;
    }
    FillLook(out, grid, time_sec);
    out.lights_first = look;
    return true;
}

/** The picture behind u_media, at most `width` x `height`: made again only when it has to be. */
QImage FolderVolumeEffect::ScaledMedia(int width, int height)
{
    const QSize size(width, height);
    if(scaled_from_ != display_frame.cacheKey() || scaled_media_.size() != size)
    {
        scaled_from_  = display_frame.cacheKey();
        scaled_media_ = display_frame.size() == size
                            ? display_frame
                            : display_frame.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    const float smoothing = GetSmoothing() / 100.0f;
    if(!movie || previous_display_frame.isNull() || smoothing <= 0.0f || gif_step_interval_ms <= 0
       || last_gif_step_ms <= 0)
    {
        return scaled_media_;
    }
    const float elapsed_ms = (float)std::max<qint64>(0, QDateTime::currentMSecsSinceEpoch() - last_gif_step_ms);
    const float a = std::clamp(elapsed_ms / std::max(1.0f, (float)gif_step_interval_ms * smoothing), 0.0f, 1.0f);
    if(a >= 0.999f)
    {
        return scaled_media_;
    }
    QImage mix = previous_display_frame.size() == size
                     ? previous_display_frame
                     : previous_display_frame.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QPainter painter(&mix);
    painter.setOpacity(a);
    painter.drawImage(0, 0, scaled_media_);
    return mix;
}

void FolderVolumeEffect::PrepareMedia(float size)
{
    float vp[13] = {};
    if(display_frame.isNull())
    {
        volume_field_.SetMedia(QImage(), false);
        PrepareLook(vp, 13);
        return;
    }

    const bool is_omni = spec_.media_layout == "omni";
    const unsigned int eff_res = CombineMediaSampling((unsigned int)std::clamp(SliderRaw("media_resolution"), 0, 100));
    const float q = eff_res / 100.0f;
    const float steps_u = 4.0f + q * q * (float)(std::max(2, display_frame.width()) - 4);
    const float steps_v = 4.0f + q * q * (float)(std::max(2, display_frame.height()) - 4);
    const bool coarse = is_omni && eff_res < 100u;
    volume_field_.SetMedia(ScaledMedia(coarse ? std::max(8, (int)std::lround(steps_u)) : display_frame.width(),
                                       coarse ? std::max(8, (int)std::lround(steps_v)) : display_frame.height()),
                           tile_repeat_enabled);

    /* Speed reaches the shader through u_time (GetMotionSeconds), so the rates below are those of Speed 100. */
    const bool still = GetSpeed() == 0;
    const float tm = std::max(0.25f, tight_mul);
    const float scroll_mul = SliderRaw("motion_scroll") / 100.0f;
    const float warp_mul = SliderRaw("motion_warp") / 100.0f;
    const float phase_mul = SliderRaw("motion_phase") / 100.0f;
    const float size_m = std::max(0.08f, size);
    const float freq = GetNormalizedFrequency();
    const float detail_raw = std::max(0.05f, GetScaledDetail());
    const float falloff = SliderRaw("ambience_dist_falloff") / 100.0f;
    const float falloff_curve = SliderRaw("ambience_falloff_curve") / 100.0f;
    const float edge_soft = SliderRaw("ambience_edge_soft") / 100.0f;
    const float propagation = SliderRaw("ambience_propagation") / 100.0f;

    if(spec_.media_layout == "projection")
    {
        const float freq_n = std::clamp(freq, 0.05f, 1.0f);
        const float zoom = std::clamp(0.40f + 0.36f * size_m, 0.32f, 2.2f);
        vp[0] = (float)std::clamp(ComboIndex("projection_mode"), 0, 3);
        vp[1] = std::clamp((0.55f + 1.65f * freq_n) / zoom, 0.12f, 6.5f); /* tiles */
        vp[2] = still ? 0.0f : scroll_mul * (0.70f + 0.18f * freq_n) * speed_mul;
        vp[3] = phase_mul;
        vp[4] = still ? 0.0f : warp_mul * (0.045f + 0.20f * std::min(1.0f, detail_raw * 0.12f)) / tm;
        vp[5] = detail_raw * tm;
        vp[6] = falloff;
        vp[7] = falloff_curve;
        vp[8] = edge_soft;
        vp[9] = propagation;
        vp[10] = std::max(2.0f, steps_u);
        vp[11] = std::max(2.0f, steps_v) + (eff_res < 100u ? 1000.0f : 0.0f);
        vp[12] = tile_repeat_enabled ? 1.0f : 0.0f;
    }
    else if(is_omni)
    {
        constexpr int kOmniShapeCount = 6;
        const float spin = SliderRaw("spin_percent") / 100.0f;
        const float spin_rate = still ? 0.0f : (0.25f + 2.6f * spin) * 1.10f * (0.55f + 1.35f * scroll_mul) * speed_mul;
        const float zoom = std::clamp(0.55f + 0.28f * size_m, 0.40f, 2.0f);
        vp[0] = (float)std::clamp(ComboIndex("base_shape"), 0, kOmniShapeCount - 1);
        vp[1] = SliderRaw("morph_percent") / 100.0f;
        vp[2] = std::clamp((0.55f + 1.65f * freq) / zoom, 0.12f, 6.5f); /* tiles */
        vp[3] = spin_rate;
        vp[4] = spin_rate * 0.71f;
        vp[5] = still ? 0.0f : phase_mul * 1.55f + scroll_mul * 0.95f;
        vp[6] = still ? 0.0f : warp_mul * (0.05f + 0.22f * std::min(1.0f, detail_raw * 0.12f)) / tm;
        vp[7] = detail_raw;
        vp[8] = falloff;
        vp[9] = falloff_curve;
        vp[10] = edge_soft;
        vp[11] = std::clamp(0.16f + 1.15f * size_m, 0.12f, 1.65f) / tm; /* radius */
        vp[12] = (tile_repeat_enabled ? 2.0f : 0.0f) + propagation;
    }
    PrepareLook(vp, 13);
}

/** Which of `count` bands, spread evenly for the ear from f_min to f_max, a frequency is in. */
static int BandOfHz(int hz, const AudioInputManager::FrequencyRange& range, int count)
{
    const float t = std::log(std::clamp((float)hz, range.low, range.high) / range.low) / std::log(range.high / range.low);
    return std::min((int)(t * (float)count), count - 1);
}

/** Levels as grey pixels: noise taken away and boosted, so that the shader needs neither. */
static void PaintLevels(QImage& picture, int row, const std::vector<float>& levels, float boost)
{
    for(int x = 0; x < picture.width(); ++x)
    {
        const float level = x < (int)levels.size() ? levels[(size_t)x] : 0.0f;
        const int g = (int)std::lround(std::clamp(AudioNoiseGate(level) * boost, 0.0f, 1.0f) * 255.0f);
        picture.setPixel(x, row, qRgba(g, g, g, 255));
    }
}

/** How loud it is, and the colour for "Per beat" and "Follow notes" where the look has no beats or notes of
 *  its own. dt: seconds since the frame before; 0 for the first, and for a second picture of the same moment. */
void FolderVolumeEffect::PrepareAudioLevels(float dt)
{
    AudioInputManager* const audio = AudioInputManager::instance();
    const float amplitude = SampleAudioVisualLevel(audio_settings);
    const float keep = audio_settings.smoothing;
    if(dt != 0.0f || audio_last_time == std::numeric_limits<float>::lowest())
    {
        audio_smoothed = keep * audio_smoothed + (1.0f - keep) * amplitude;

        const float band_keep = std::min(keep, 0.95f);
        /* Bass, middle and treble: thirds of the range the look listens to. Note Sparkle listens to high notes
           only and still breathes with the bass. */
        float from[4] = {40.0f, 200.0f, 2500.0f, 12000.0f};
        if(spec_.audio_preset != "high_sparkle")
        {
            const float bottom = std::max(20.0f, (float)audio_settings.low_hz);
            const float third  = std::cbrt(std::max(1.0f, (float)audio_settings.high_hz / bottom));
            for(int i = 0; i < 4; ++i)
            {
                from[i] = bottom * std::pow(third, (float)i);
            }
        }
        const float low  = audio->getBandSlowEnergyHz(from[0], from[1]);
        const float mid  = audio->getBandSlowEnergyHz(from[1], from[2]);
        const float high = audio->getBandSlowEnergyHz(from[2], from[3]);
        audio_band_lo  = band_keep * audio_band_lo + (1.0f - band_keep) * low;
        audio_band_mid = band_keep * audio_band_mid + (1.0f - band_keep) * mid;
        audio_band_hi  = band_keep * audio_band_hi + (1.0f - band_keep) * high;

        const float drive = ApplyAudioVisualIntensity(amplitude, audio_settings);
        audio_time_boost = std::fmod(audio_time_boost
                                         + (0.35f + 1.8f * audio_band_lo + 0.4f * drive) * GetNormalizedSpeed()
                                               * speed_mul * dt,
                                     1000.0f);

        const bool running = audio->isRunning();
        const int trigger = SliderRaw("onset_trigger"); /* only looks with pulses have the slider */
        const float strength =
            running ? audio_beat_detector.Next(dt, audio_settings, trigger > 0 ? std::clamp(trigger / 100.0f, 0.05f, 0.95f) : 0.32f)
                    : 0.0f;
        if(strength > 0.0f)
        {
            audio_pulses.push_back({time_sec, strength, audio_beats++});
        }
        const float follow = 1.0f - std::exp(-dt * 8.0f);
        audio_beat_color += ((float)audio_beats - audio_beat_color) * follow;
        if(running)
        {
            const float turn = audio->getDominantNoteHue01() - audio_note_hue;
            audio_note_hue += (turn - std::round(turn)) * follow; /* the short way round */
            audio_note_hue -= std::floor(audio_note_hue);
        }
    }
    audio_fill_cached = ApplyAudioIntensity(keep > 0.0f ? audio_smoothed : amplitude, audio_settings);
}

/** One pixel per band of the spectrum. */
void FolderVolumeEffect::PrepareAudioBands(float dt)
{
    AudioInputManager* const audio = AudioInputManager::instance();
    const std::vector<float> levels = audio->getBands();
    const AudioInputManager::FrequencyRange range = audio->getRange();
    const int a = BandOfHz(audio_settings.low_hz, range, AudioInputManager::kBands);
    const int b = BandOfHz(audio_settings.high_hz, range, AudioInputManager::kBands);
    const int first = std::min(a, b);
    const int count = std::abs(b - a) + 1;
    audio_smoothed_bands.resize((size_t)count, 0.0f);
    if(dt != 0.0f)
    {
        const float keep = audio_settings.smoothing;
        for(int i = 0; i < count; ++i)
        {
            audio_smoothed_bands[(size_t)i] =
                keep * audio_smoothed_bands[(size_t)i] + (1.0f - keep) * levels[(size_t)(first + i)];
        }
    }
    QImage picture(count, 1, QImage::Format_RGBA8888);
    PaintLevels(picture, 0, audio_smoothed_bands, audio_settings.peak_boost);
    volume_field_.SetMedia(picture, false);

    audio_band_count_cached = (float)count;
    audio_roll_phase_cached = std::fmod(time_sec * (SliderRaw("roll_speed") / 100.0f) * speed_mul + 1000.0f, 1.0f);
}

/** The spectrum now, or how it was: newest in the top row. */
void FolderVolumeEffect::PrepareAudioSpectrogram()
{
    constexpr int kColumns = 64;
    constexpr int kRows = 72;
    const bool history = ComboIndex("display_mode") == 1;
    /* Scroll speed 50 lets one row in 60 times a second. */
    const float push_interval = (history ? 50.0f / std::max(5.0f, (float)SliderRaw("scroll_speed")) : 1.0f) / 60.0f;
    if(audio_spectrogram_history.size() != kRows)
    {
        audio_spectrogram_history.assign(kRows, std::vector<float>(kColumns, 0.0f));
        audio_column_smoothed.assign(kColumns, 0.0f);
        audio_spectrogram_newest = 0;
        audio_last_spectrogram_push = std::numeric_limits<float>::lowest();
    }

    AudioInputManager* const audio = AudioInputManager::instance();
    const bool jumped_back = time_sec < audio_last_spectrogram_push;
    if(jumped_back || time_sec - audio_last_spectrogram_push >= push_interval)
    {
        audio_last_spectrogram_push = time_sec;
        const std::vector<float> spectrum = audio->getSpectrum(kColumns);
        const AudioInputManager::FrequencyRange range = audio->getRange();
        const int a = BandOfHz(audio_settings.low_hz, range, kColumns);
        const int b = BandOfHz(audio_settings.high_hz, range, kColumns);
        const float keep = audio_settings.smoothing;
        audio_spectrogram_newest = (audio_spectrogram_newest + 1) % kRows;
        std::vector<float>& row = audio_spectrogram_history[(size_t)audio_spectrogram_newest];
        for(int col = 0; col < kColumns; ++col)
        {
            float level = 0.0f;
            if(col >= std::min(a, b) && col <= std::max(a, b))
            {
                const int eq = col * AudioInputManager::kBands / kColumns;
                level = std::min(spectrum[(size_t)col] * audio->getEqGain(eq), 1.0f);
            }
            row[(size_t)col] = level;
            audio_column_smoothed[(size_t)col] = keep * audio_column_smoothed[(size_t)col] + (1.0f - keep) * level;
        }
    }

    audio_bar_edge_cached = 0.05f / audio_settings.falloff;

    const float boost = audio_settings.peak_boost;
    QImage picture(kColumns, history ? kRows : 1, QImage::Format_RGBA8888);
    for(int age = 0; age < picture.height(); ++age)
    {
        PaintLevels(picture, age,
                    history ? audio_spectrogram_history[(size_t)((audio_spectrogram_newest - age + kRows) % kRows)]
                            : audio_column_smoothed,
                    boost);
    }
    volume_field_.SetMedia(picture, false);
}

/** The five newest beats, each a wave on its way: params 14 and up, age and strength. */
void FolderVolumeEffect::PrepareAudioPulses(const EffectGridAxisHalfExtents& half, float detail, float size,
                                            float (&params)[24])
{
    constexpr float kExplosionFill = 3.0f;
    const bool classic = audio_settings.beat_wave_mode == AudioBeatWaveMode::ClassicWave;
    const float radius = std::max(EffectGridMedianOfHalfExtents(half) * 1.7320508f * kExplosionFill, 1e-3f);
    audio_radius_basis_cached = radius;
    const float half_width = (0.006f + 0.048f / std::max(0.25f, audio_settings.falloff)) * std::clamp(size, 0.2f, 2.0f)
                             / std::max(0.35f, tight_mul) * std::clamp(0.82f + 0.18f * detail, 0.65f, 1.2f);
    audio_pulse_half_w_cached = radius * std::max(half_width, 0.0035f);
    audio_max_travel_cached   = classic ? 1.35f * audio_settings.wave_spread : radius * (0.88f + 0.12f * size);
    audio_pulse_speed_cached  = GetNormalizedSpeed() * speed_mul * audio_settings.wave_spread;
    audio_pulse_decay_cached  = audio_settings.wave_decay * (classic ? 2.0f : 2.35f);
    audio_pulse_hw_cached     = half.hw;
    audio_pulse_hh_cached     = half.hh;
    audio_pulse_hd_cached     = half.hd;
    FillParams(params, 14, detail, size);

    std::fill(std::begin(audio_packed_color_slots), std::end(audio_packed_color_slots), 0u);
    for(int i = 0; i < kPulses; ++i)
    {
        const int at = (int)audio_pulses.size() - 1 - i;
        params[14 + i * 2] = at >= 0 ? time_sec - audio_pulses[(size_t)at].birth_time : -1.0f;
        params[15 + i * 2] = at >= 0 ? audio_pulses[(size_t)at].strength : 0.0f;
        audio_packed_color_slots[i] = at >= 0 ? audio_pulses[(size_t)at].color_slot : 0u;
    }
}

/** The loudest notes: params 12 and up, hue and strength. */
void FolderVolumeEffect::PrepareAudioNotes(float detail, float size, float (&params)[24])
{
    constexpr int kNotes = 4;
    FillParams(params, 12, detail, size);
    params[6]  = 0.0f;
    params[21] = time_sec * speed_mul * GetNormalizedSpeed();
    AudioInputManager* const audio = AudioInputManager::instance();
    if(!audio->isRunning())
    {
        return;
    }
    const float drive = audio->getNoteDrive01();
    params[6] = std::max(drive, audio->getBandSlowEnergyHz(2800.0f, 14000.0f));
    int count = 0;
    for(const AudioInputManager::NotePeak& note : audio->getActiveNotes())
    {
        if(count < kNotes && note.amp >= 0.10f)
        {
            const float hue = note.mean / 12.0f;
            params[12 + count * 2] = hue - std::floor(hue);
            params[13 + count * 2] = std::min(note.amp, 1.0f);
            ++count;
        }
    }
    if(count == 0 && drive > 0.05f)
    {
        params[12] = audio->getDominantNoteHue01();
        params[13] = drive;
        count = 1;
    }
    params[20] = (float)count;
}

/** The look's own params, as its header lists them. */
int FolderVolumeEffect::FillParams(float (&params)[24], int most, float detail, float size) const
{
    const int count = std::min(most, (int)spec_.params.size());
    for(int i = 0; i < count; ++i)
    {
        params[i] = ParamValue(spec_.params[(size_t)i], detail, size);
    }
    return count;
}

void FolderVolumeEffect::PrepareGpuFields(float time_sec, const GridContext3D& grid)
{
    this->time_sec = time_sec;
    TuneToLights(grid);
    const EffectStratumBlend::BandBlendScalars middle =
        EffectStratumBlend::MiddleBand(GetStratumLayoutMode(), GetStratumTuning());
    speed_mul = middle.speed_mul;
    tight_mul = middle.tight_mul;
    progress = CalculateProgress(time_sec) * speed_mul;

    /* The box the lights are in (VolumePlace), and the gizmo. */
    EffectGridAxisHalfExtents half{1.0f, 1.0f, 1.0f};
    GetVolumeHalfExtents(grid, half.hw, half.hh, half.hd);
    const float med = std::max(EffectGridMedianOfHalfExtents(half), 1e-4f);
    atlas_sx = std::max(0.25f, 2.0f * half.hw / med);
    atlas_sy = std::max(0.25f, 2.0f * half.hh / med);
    atlas_sz = std::max(0.25f, 2.0f * half.hd / med);

    const GpuField::Place place = VolumePlace(grid);
    const Vector3D low  = PlaceOf(place, {grid.min_x, grid.min_y, grid.min_z});
    const Vector3D high = PlaceOf(place, {grid.max_x, grid.max_y, grid.max_z});
    room_xmin = low.x;
    room_ymin = low.y;
    room_zmin = low.z;
    room_xmax = high.x;
    room_ymax = high.y;
    room_zmax = high.z;
    DescribeRoom(volume_field_, grid, GetRoomLayout());

    const float detail = std::max(0.05f, GetScaledDetail()) * tight_mul;
    const float size = GetNormalizedSize();
    if(spec_.uses_media)
    {
        PrepareMedia(size);
        return;
    }

    float params[24] = {};
    int count = 24;
    if(spec_.uses_audio)
    {
        const bool first = audio_last_time == std::numeric_limits<float>::lowest();
        const float dt = first ? 0.0f : std::clamp(time_sec - audio_last_time, 0.0f, 0.1f);
        PrepareAudioLevels(dt);
        const float fade = 2.0f * audio_settings.wave_decay;
        audio_pulses.erase(std::remove_if(audio_pulses.begin(), audio_pulses.end(),
                                          [this, fade](const AudioPulseEntry& p) {
                                              const float age = this->time_sec - p.birth_time;
                                              return age < 0.0f || age > 2.6f
                                                     || p.strength * std::exp(-fade * age) < 0.003f;
                                          }),
                           audio_pulses.end());
        audio_last_time = time_sec;
        if(spec_.audio_media == "bands")
        {
            PrepareAudioBands(dt);
        }
        else if(spec_.audio_media == "spectrogram")
        {
            PrepareAudioSpectrogram();
        }
    }
    if(HasPulses())
    {
        PrepareAudioPulses(half, detail, size, params);
    }
    else if(spec_.audio_preset == "high_sparkle")
    {
        PrepareAudioNotes(detail, size, params);
    }
    else
    {
        count = FillParams(params, 24, detail, size);
    }
    PrepareLook(params, count);
}

void FolderVolumeEffect::PrepareLook(const float* params, int count)
{
    /* u_time contract (all engines): Speed-scaled seconds, = wall seconds at Speed 100. Ages (audio pulses)
       stay in wall seconds, in the params. */
    if(!volume_field_.Prepare(GetMotionSeconds(time_sec), params, count) && error_label)
    {
        error_label->ShowError(volume_field_.Error());
    }
}

void FolderVolumeEffect::ResetAudio()
{
    audio_last_time = std::numeric_limits<float>::lowest();
    audio_smoothed = 0.0f;
    audio_band_lo = 0.0f;
    audio_band_mid = 0.0f;
    audio_band_hi = 0.0f;
    audio_time_boost = 0.0f;
    audio_smoothed_bands.clear();
    audio_spectrogram_history.clear();
    audio_pulses.clear();
    audio_beat_detector = {};
    audio_beats = 0u;
    audio_beat_color = 0.0f;
}

nlohmann::json FolderVolumeEffect::SaveSettings() const
{
    nlohmann::json j = SpatialEffect3D::SaveSettings();
    if(!spec_.patterns.empty())
    {
        const int idx = std::clamp(pattern_index, 0, (int)spec_.patterns.size() - 1);
        j[spec_.pattern_key] = spec_.pattern_from_kernels ? std::string(SpatialPatternKernelId(idx))
                                                          : spec_.patterns[(size_t)idx].name.toStdString();
    }
    for(size_t i = 0; i < spec_.combos.size(); ++i)
    {
        j[spec_.combos[i].key] = combo_values[i];
    }
    for(size_t i = 0; i < spec_.sliders.size(); ++i)
    {
        if(spec_.sliders[i].save_unit)
        {
            j[spec_.sliders[i].key] = slider_values[i] / 100.0;
        }
        else
        {
            j[spec_.sliders[i].key] = slider_values[i];
        }
    }
    if(spec_.uses_audio)
    {
        AudioReactiveSaveToJson(j, audio_settings);
    }
    if(spec_.uses_media)
    {
        j["media_path"] = media_path.toStdString();
        j["tile_repeat_enabled"] = tile_repeat_enabled;
    }
    return j;
}

void FolderVolumeEffect::LoadSettings(const nlohmann::json& settings)
{
    SpatialEffect3D::LoadSettings(settings);
    SyncEffectStripColormapPanelFromModel();
    if(settings.contains(spec_.pattern_key) && settings[spec_.pattern_key].is_string())
    {
        const std::string saved = settings[spec_.pattern_key].get<std::string>();
        for(int i = 0; i < (int)spec_.patterns.size(); ++i)
        {
            const std::string id = spec_.pattern_from_kernels ? std::string(SpatialPatternKernelId(i))
                                                              : spec_.patterns[(size_t)i].name.toStdString();
            if(id == saved)
            {
                pattern_index = i;
            }
        }
        if(spec_.pattern_from_kernels)
        {
            LoadLook();
        }
    }
    for(size_t i = 0; i < spec_.combos.size(); ++i)
    {
        const std::string& key = spec_.combos[i].key;
        if(!settings.contains(key) || !settings[key].is_number_integer())
        {
            continue;
        }
        const int count = std::max(1, (int)spec_.combos[i].options.size());
        combo_values[i] = std::clamp(settings[key].get<int>(), 0, count - 1);
    }
    for(size_t i = 0; i < spec_.sliders.size(); ++i)
    {
        const std::string& key = spec_.sliders[i].key;
        if(!settings.contains(key) || !settings[key].is_number())
        {
            continue;
        }
        int stored = 0;
        if(spec_.sliders[i].save_unit)
        {
            stored = (int)std::lround(settings[key].get<double>() * 100.0);
        }
        else
        {
            stored = (int)std::lround(settings[key].get<double>());
        }
        slider_values[i] = std::clamp(stored, spec_.sliders[i].min, spec_.sliders[i].max);
    }
    SyncCustomUiFromModel();
    if(spec_.uses_audio)
    {
        AudioReactiveLoadFromJson(audio_settings, settings);
        ResetAudio();
        AudioReactiveUi::SyncSettings(GetCustomSettingsHost(), audio_settings);
    }
    if(spec_.uses_media)
    {
        if(settings.contains("media_path") && settings["media_path"].is_string())
        {
            LoadMediaFile(QString::fromStdString(settings["media_path"].get<std::string>()));
        }
        if(settings.contains("tile_repeat_enabled") && settings["tile_repeat_enabled"].is_boolean())
        {
            tile_repeat_enabled = settings["tile_repeat_enabled"].get<bool>();
            if(tile_repeat_check)
            {
                tile_repeat_check->setChecked(tile_repeat_enabled);
            }
        }
    }
}
