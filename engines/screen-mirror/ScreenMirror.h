// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCREENMIRROR_H
#define SCREENMIRROR_H

#include "SpatialEffect3D.h"
#include "ScreenCaptureManager.h"

#include <QPointer>

#include <algorithm>
#include <chrono>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class CaptureZonesWidget;
class DisplayPlane3D;
class PluginCardSection;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSlider;
class QStackedWidget;
class ScreenMirrorMonitorPanel;

/** A part of the screen lights may show: 0..1, v up. */
struct CaptureZone
{
    CaptureZone() = default;
    CaptureZone(float u0, float u1, float v0, float v1)
        : u_min(std::min(u0, u1)), u_max(std::max(u0, u1)), v_min(std::min(v0, v1)), v_max(std::max(v0, v1))
    {
    }

    float u_min = 0.0f;
    float u_max = 1.0f;
    float v_min = 0.0f;
    float v_max = 1.0f;
    bool enabled = true;
    std::string name = "Zone";
};

class ScreenMirror : public SpatialEffect3D
{
    Q_OBJECT

    friend class ScreenMirrorMonitorPanel;

public:
    explicit ScreenMirror(QWidget* parent = nullptr);

    EffectInfo3D GetEffectInfo() const override;
    void SetupCustomUI(QWidget* parent) override;
    QString CardStatusText(int& level) const override;
    void PrepareGpuFields(float time_sec, const GridContext3D& grid) override;
    void AskLights(const LightSet& set, float time, const GridContext3D& grid, bool canvas) override;
    std::vector<RGBColor> TakeLights(const LightSet& set, bool canvas) override;
    bool TryFillGpuRoomGridOverlayLayer(struct GpuRoomGridOverlayLayer& out,
                                        const GridContext3D& grid,
                                        float time_sec) override;
    bool UsesSpatialSamplingQuantization() const override { return false; }

    nlohmann::json SaveSettings() const override;
    void LoadSettings(const nlohmann::json& settings) override;

    void RefreshMonitorStatus();

    bool ShouldShowCalibrationPattern(const std::string& plane_name) const;
    bool ShouldShowScreenPreview(const std::string& plane_name) const;

    /** How one display lights the room. The effect has these for the displays added to it only. */
    struct MonitorSettings
    {
        bool enabled = true;

        float scale = 1.0f;
        bool scale_inverted = true;

        float smoothing_time_ms = 0.0f;
        float brightness_multiplier = 1.0f;
        float brightness_threshold = 0.0f;
        float white_rolloff = 0.0f;
        float vibrance = 1.0f;
        float led_output_gain_r = 1.0f;
        float led_output_gain_g = 1.0f;
        float led_output_gain_b = 1.0f;
        float black_bar_top_percent = 0.0f;
        float black_bar_bottom_percent = 0.0f;
        float black_bar_left_percent = 0.0f;
        float black_bar_right_percent = 0.0f;
        bool black_bar_link_vertical = true;
        bool black_bar_link_horizontal = true;

        float edge_softness = 25.0f;
        float propagation_speed_mm_per_ms = 0.0f;
        float wave_time_to_edge_sec = 0.0f;
        float falloff_curve_exponent = 1.0f;

        bool show_calibration_pattern = false;
        bool show_screen_preview = false;

        std::vector<CaptureZone> capture_zones = {CaptureZone()};

        /** The controls of its page, while there is one. The sliders: kSliderSettings. */
        struct Widgets
        {
            QPointer<QWidget> page;
            QPointer<QSlider> scale;
            QPointer<QCheckBox> scale_invert;
            QPointer<QSlider> smoothing;
            QPointer<QSlider> brightness;
            QPointer<QSlider> brightness_threshold;
            QPointer<QSlider> white_rolloff;
            QPointer<QSlider> vibrance;
            QPointer<QSlider> gain_r;
            QPointer<QSlider> gain_g;
            QPointer<QSlider> gain_b;
            QPointer<QSlider> black_bar_top;
            QPointer<QSlider> black_bar_bottom;
            QPointer<QSlider> black_bar_left;
            QPointer<QSlider> black_bar_right;
            QPointer<QCheckBox> black_bar_link_vertical;
            QPointer<QCheckBox> black_bar_link_horizontal;
            QPointer<QSlider> softness;
            QPointer<QSlider> propagation_speed;
            QPointer<QDoubleSpinBox> wave_time_to_edge;
            QPointer<QSlider> falloff_curve;
            QPointer<QCheckBox> calibration_pattern;
            QPointer<QCheckBox> screen_preview;
            QPointer<CaptureZonesWidget> zones;
        };
        Widgets widgets;
    };

signals:
    /** A display was added or removed, so there are other boxes on the page. */
    void DisplaysChanged();

private slots:
    void OnParameterChanged();

private:
    void RefreshFrameCache(const GridContext3D& grid);
    void EnsureOneDisplay();
    void AddDisplay(const std::string& plane_name);
    void RemoveDisplay(const std::string& plane_name);
    void RemoveDisplayPage(MonitorSettings& settings);
    void FillAddDisplayMenu();
    std::string ShownDisplay() const;
    void ShowDisplay();
    void SyncDisplayPicker();
    void UpdateStatusText();
    void SyncMonitorSettingsToUI(MonitorSettings& msettings);

    int capture_quality = 5;
    int capture_backend_mode = 0;
    QPointer<QComboBox> capture_quality_combo;
    QPointer<QComboBox> capture_backend_combo;
    /* The Display tile: which of the displays added the tiles under it are about, and that one's basics. */
    QPointer<PluginCardSection> display_tile;
    QPointer<QLabel> no_displays_label;
    QPointer<QComboBox> display_combo;
    QPointer<QComboBox> source_combo;
    QPointer<QCheckBox> display_enabled_check;
    QPointer<QPushButton> add_display_button;
    QPointer<QPushButton> remove_display_button;
    QPointer<QLabel> display_status_label;
    QPointer<QStackedWidget> display_stack;
    std::map<std::string, MonitorSettings> monitor_settings; /* the displays added, by display plane name */
    bool in_parameter_change_ = false;

    std::uint64_t frame_cache_sequence_ = 0;
    std::unordered_map<std::string, std::shared_ptr<CapturedFrame>> frame_cache_; /* by capture source */

    /** One light's wave of light: what it would have shown lately, newest last. */
    struct Seen
    {
        std::chrono::steady_clock::time_point at;
        std::uint64_t                         frame_id = 0;
        QByteArray                            colors; /* RGBA8 per light; the last is how much this screen counts */
    };
    /** One screen at one set of lights. */
    struct ScreenAtLights
    {
        std::vector<float> points;
        std::deque<Seen>   seen;
        std::shared_ptr<const CapturedFrame> frame;
        EffectGpu::InputRef picture; /* of `frame` */
        int                 slot = 0;
    };
    std::map<std::pair<std::string, bool>, ScreenAtLights> screens_at_lights_; /* by screen, and canvas or not */

    struct SampleMonitor
    {
        DisplayPlane3D* plane;
        MonitorSettings* settings;
        Vector3D falloff_origin;
        bool calibration;
        float wave_speed;
        float max_distance_mm;
        std::shared_ptr<const CapturedFrame> latest; /* or the calibration pattern */
    };
    ScreenAtLights& AtLights(const SampleMonitor& monitor, bool canvas);
    std::vector<SampleMonitor> sample_tick_;
    float tick_scale_mm_ = 10.0f;
    float smooth_ms_ = 0.0f;
};

#endif
