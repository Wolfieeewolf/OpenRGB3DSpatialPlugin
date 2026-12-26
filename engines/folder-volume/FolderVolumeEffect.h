// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef FOLDERVOLUMEEFFECT_H
#define FOLDERVOLUMEEFFECT_H

#include "SpatialEffect3D.h"
#include "gpu/GpuField.h"
#include "AudioReactiveCommon.h"

#include <QImage>
#include <QPointer>
#include <QString>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

class QCheckBox;
class EffectSliderRow;
class QComboBox;
class QLabel;
class QMovie;
class QPushButton;
class QTimer;
class ShaderErrorLabel;

struct FolderVolumeSpec
{
    std::string class_name;
    std::string ui_name;
    std::string category = "Volume";
    std::string shader_id;
    std::string pattern_key = "pattern_type";
    int pattern_index_default = 0;
    bool finish_depth = false;
    bool finish_hex = false;
    bool finish_rgb = false;
    bool finish_light = false;
    int speed = 0; /* what Speed starts at */
    bool uses_media = false;
    bool rainbow = false;
    bool show_speed = false;
    bool show_brightness = false;
    bool show_frequency = false;
    bool show_detail = false;
    bool show_size = false;
    bool show_fps = false;
    bool show_color = false;
    bool show_surface = false;
    bool show_path = false;
    bool show_thickness = false;
    bool show_edge = false;
    bool show_count = false;
    bool show_plane = false;
    bool finish_atlas = false;
    bool finish_surface = false;
    bool finish_audio = false;
    bool uses_audio = false;
    bool sample_room = false;
    int resolution = 0;
    /** Header `particles:` - how many glowing particles particleMain gives (swarm.glsl); 0: a few to read one by one. */
    int particles = 0;
    bool height_bands = false;
    bool pattern_from_kernels = false;
    std::string audio_preset;
    std::string audio_media;
    std::string shader_override;
    /** Header `media_layout:` — projection | omni (empty = generic media). */
    std::string media_layout;
    /** Header `instances:` — when >0, forces SpatialEffect3D::effect_instance_count. */
    int effect_instances = 0;
    std::vector<std::string> params;
    struct Slider
    {
        std::string key;
        QString label;
        QString tip;
        int min = 0;
        int max = 100;
        int value = 0;
        bool save_unit = false;
        bool show_percent = false;
    };
    std::vector<Slider> sliders;
    std::vector<float> flow;
    struct Pattern
    {
        QString name;
        QString tip;
    };
    struct Combo
    {
        std::string key;
        QString label;
        QString tip;
        int value = 0;
        std::vector<Pattern> options;
    };
    std::vector<Combo> combos;
    struct Step
    {
        int kind = 0;
        int index = 0;
    };
    std::vector<Step> steps;
    /** `@chooser:0,2,5` on a slider:, a combo: or a global: name - show that control only while the
        chooser (pattern_key or a combo key) is on one of these entries. */
    struct When
    {
        std::string control;
        std::string chooser;
        std::vector<int> entries;
    };
    std::vector<When> whens;
    QString pattern_label = QStringLiteral("Pattern:");
    std::vector<RGBColor> colors;
    std::vector<Pattern> patterns;
};

class FolderVolumeEffect : public SpatialEffect3D
{
    Q_OBJECT

public:
    explicit FolderVolumeEffect(FolderVolumeSpec spec, QWidget* parent = nullptr);
    ~FolderVolumeEffect() override;

    EffectInfo3D GetEffectInfo() const override;
    void SetupCustomUI(QWidget* parent) override;
    void PrepareGpuFields(float time_sec, const GridContext3D& grid) override;
    bool TryFillGpuRoomGridOverlayLayer(struct GpuRoomGridOverlayLayer& out,
                                        const GridContext3D& grid,
                                        float time_sec) override;
    bool UsesSpatialSamplingQuantization() const override;

    nlohmann::json SaveSettings() const override;
    void LoadSettings(const nlohmann::json& settings) override;

    void SetSpeed(unsigned int speed) override;

protected:
    bool FillLightsLayer(struct GpuRoomGridOverlayLayer& out, const GridContext3D& grid, float time_sec) override;

private slots:
    void OnBrowseMedia();
    void OnGifFrameTimerTimeout();

private:
    float ParamValue(const std::string& name, float detail, float size) const;
    int SliderRaw(const std::string& key) const;
    /** The look asks for this `param:`. */
    bool UsesParam(const char* name) const;
    int ComboIndex(const std::string& key) const;
    /** Beats become waves. */
    bool HasPulses() const;
    int FinishMode() const;
    /** The look's shader; with the chosen kernel in front for a look that plays them. */
    void LoadLook();
    void FillLook(struct GpuRoomGridOverlayLayer& out, const GridContext3D& grid, float time_sec);
    void FillPulseColors(struct GpuRoomGridOverlayLayer& out, int stops) const;

    int FillParams(float (&params)[24], int most, float detail, float size) const;
    void PrepareMedia(float size);
    QImage ScaledMedia(int width, int height);
    void PrepareAudioLevels(float dt);
    void PrepareAudioBands(float dt);
    void PrepareAudioSpectrogram();
    void PrepareAudioPulses(const EffectGridAxisHalfExtents& half, float detail, float size, float (&params)[24]);
    void PrepareAudioNotes(float detail, float size, float (&params)[24]);
    void ResetAudio();

    /** This frame's time and params to the look; says on screen when it can't run. */
    void PrepareLook(const float* params, int count);
    void ClearMovie();
    void LoadMediaFile(const QString& path);
    void ShowMediaError();
    void PublishDisplayFrame(const QImage& src);
    void ApplyGifPlaybackSpeed();
    void BindMediaAmbienceBlock(class QVBoxLayout* layout);
    /** Hide the controls the chosen mode has no use for (header `@chooser:`). */
    void ShowControlsForMode();
    /** Show the loaded slider / combo / mode values; controls are built before settings load. */
    void SyncCustomUiFromModel();

    FolderVolumeSpec spec_;
    QComboBox* pattern_combo = nullptr;
    int pattern_index = 0;
    std::vector<int> combo_values;
    std::vector<int> slider_values;
    std::vector<QPointer<EffectSliderRow>> slider_rows_;
    std::vector<QPointer<QComboBox>> combo_boxes_;
    float progress = 0.0f;
    float time_sec = 0.0f;
    float speed_mul = 1.0f;
    float tight_mul = 1.0f;
    float atlas_sx = 2.0f;
    float atlas_sy = 2.0f;
    float atlas_sz = 2.0f;
    float atlas_ax = 1.0f;
    float atlas_az = 1.0f;
    float room_ymin = 0.0f;
    float room_ymax = 1.0f;
    float room_xmin = 0.0f;
    float room_xmax = 1.0f;
    float room_zmin = 0.0f;
    float room_zmax = 1.0f;
    GpuField volume_field_{GpuField::Kind::Volume};

    AudioReactiveSettings3D audio_settings;
    float audio_last_time = std::numeric_limits<float>::lowest(); /* of the frame before */
    float audio_smoothed = 0.0f;
    float audio_fill_cached = 0.0f;
    float audio_band_lo = 0.0f;
    float audio_band_mid = 0.0f;
    float audio_band_hi = 0.0f;
    float audio_time_boost = 0.0f;

    float audio_band_count_cached = 0.0f;
    float audio_roll_phase_cached = 0.0f;
    float audio_bar_edge_cached = 0.02f;
    std::vector<float> audio_smoothed_bands;
    std::vector<std::vector<float>> audio_spectrogram_history; /* a ring of rows */
    int audio_spectrogram_newest = 0;
    std::vector<float> audio_column_smoothed;
    float audio_last_spectrogram_push = std::numeric_limits<float>::lowest();

    struct AudioPulseEntry
    {
        float birth_time = 0.0f;
        float strength = 0.0f;
        std::uint32_t color_slot = 0u;
    };
    static constexpr int kPulses = 5; /* as many as the shader draws */
    AudioBeatDetector audio_beat_detector;
    std::vector<AudioPulseEntry> audio_pulses;
    std::uint32_t audio_beats = 0u;
    float audio_beat_color = 0.0f; /* follows audio_beats, without jumps */
    float audio_note_hue = 0.0f;   /* follows the loudest note */
    std::uint32_t audio_packed_color_slots[kPulses] = {};
    float audio_radius_basis_cached = 1.0f;
    float audio_pulse_half_w_cached = 0.05f;
    float audio_max_travel_cached = 1.0f;
    float audio_pulse_speed_cached = 0.0f;
    float audio_pulse_hw_cached = 1.0f;
    float audio_pulse_hh_cached = 1.0f;
    float audio_pulse_hd_cached = 1.0f;
    float audio_pulse_decay_cached = 2.0f;

    QPointer<ShaderErrorLabel> error_label;
    QPushButton* browse_button = nullptr;
    QLabel* path_label = nullptr;
    QCheckBox* tile_repeat_check = nullptr;
    QString media_path;
    QMovie* movie = nullptr;
    QTimer* gif_frame_timer = nullptr;
    bool tile_repeat_enabled = false;
    QImage display_frame;
    QImage previous_display_frame; /* GIF: melts into display_frame */
    QImage scaled_media_;
    qint64 scaled_from_ = 0;
    qint64 last_gif_step_ms = 0;
    int gif_step_interval_ms = 0;
};

#endif
