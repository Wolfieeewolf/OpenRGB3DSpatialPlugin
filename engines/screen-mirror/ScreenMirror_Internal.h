// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCREENMIRROR_INTERNAL_H
#define SCREENMIRROR_INTERNAL_H

#include "ScreenMirror.h"
#include "ScreenCaptureManager.h"
#include "DisplayPlane3D.h"
#include "DisplayPlaneManager.h"
#include "PluginCardSection.h"

#include <QCheckBox>
#include <QString>
#include <QWidget>

#include <cstddef>
#include <string>
#include <vector>

constexpr int kWhiteRolloffSliderMax = 125;
constexpr float kWhiteRolloffStoredMax = static_cast<float>(kWhiteRolloffSliderMax) / 100.0f;

constexpr std::size_t kMaxCaptureZonesPerMonitor = 64u;
constexpr std::size_t kMaxCaptureZoneNameChars = 128u;

/** A slider of a display's page and the setting it is saved as: position = setting x scale, low..high. */
struct SliderSetting
{
    const char* key;
    float ScreenMirror::MonitorSettings::*value;
    QPointer<QSlider> ScreenMirror::MonitorSettings::Widgets::*slider;
    float scale;
    int low;
    int high;
};

inline constexpr SliderSetting kSliderSettings[] = {
#define SLIDER_SETTING(setting, slider, scale, low, high) \
    {#setting, &ScreenMirror::MonitorSettings::setting, &ScreenMirror::MonitorSettings::Widgets::slider, scale, low, high}
    SLIDER_SETTING(scale,                       scale,                100.0f, 0,  100),
    SLIDER_SETTING(smoothing_time_ms,           smoothing,            1.0f,   0,  500),
    SLIDER_SETTING(brightness_multiplier,       brightness,           100.0f, 0,  100),
    SLIDER_SETTING(brightness_threshold,        brightness_threshold, 1.0f,   0,  255),
    SLIDER_SETTING(white_rolloff,               white_rolloff,        100.0f, 0,  kWhiteRolloffSliderMax),
    SLIDER_SETTING(vibrance,                    vibrance,             100.0f, 0,  200),
    SLIDER_SETTING(led_output_gain_r,           gain_r,               100.0f, 50, 200),
    SLIDER_SETTING(led_output_gain_g,           gain_g,               100.0f, 50, 200),
    SLIDER_SETTING(led_output_gain_b,           gain_b,               100.0f, 50, 200),
    SLIDER_SETTING(black_bar_top_percent,       black_bar_top,        1.0f,   0,  49),
    SLIDER_SETTING(black_bar_bottom_percent,    black_bar_bottom,     1.0f,   0,  49),
    SLIDER_SETTING(black_bar_left_percent,      black_bar_left,       1.0f,   0,  49),
    SLIDER_SETTING(black_bar_right_percent,     black_bar_right,      1.0f,   0,  49),
    SLIDER_SETTING(edge_softness,               softness,             1.0f,   0,  100),
    SLIDER_SETTING(propagation_speed_mm_per_ms, propagation_speed,    1.0f,   0,  100),
    SLIDER_SETTING(falloff_curve_exponent,      falloff_curve,        100.0f, 50, 200),
#undef SLIDER_SETTING
};

inline bool CaptureSourceIdIsPrimary(const std::string& source_id)
{
    for(const CaptureSourceInfo& info : ScreenCaptureManager::Instance().GetAvailableSources())
    {
        if(info.id == source_id)
        {
            return info.is_primary;
        }
    }
    return false;
}

inline bool DefaultMonitorEnabledForPlane(DisplayPlane3D* plane)
{
    std::vector<DisplayPlane3D*> planes = DisplayPlaneManager::instance()->GetDisplayPlanes();
    if(!plane || planes.empty())
    {
        return true;
    }
    DisplayPlane3D* primary_plane = nullptr;
    for(DisplayPlane3D* p : planes)
    {
        if(!p)
        {
            continue;
        }
        if(CaptureSourceIdIsPrimary(p->GetCaptureSourceId()))
        {
            primary_plane = p;
            break;
        }
    }
    if(primary_plane)
    {
        return plane == primary_plane;
    }
    return plane == planes[0];
}

inline DisplayPlane3D* FindDisplayPlaneByName(const std::string& name)
{
    for(DisplayPlane3D* p : DisplayPlaneManager::instance()->GetDisplayPlanes())
    {
        if(p && p->GetName() == name)
        {
            return p;
        }
    }
    return nullptr;
}

inline void SyncCalibrationChrome(QCheckBox* check)
{
    if(!check)
    {
        return;
    }
    const bool on = check->isChecked();
    check->setText(on
        ? QStringLiteral("Calibrating (test pattern on LEDs)")
        : QStringLiteral("Show calibration pattern"));
    for(QWidget* w = check->parentWidget(); w; w = w->parentWidget())
    {
        if(PluginCardSection* section = qobject_cast<PluginCardSection*>(w))
        {
            section->setSummary(on ? QStringLiteral("Calibrating") : QString());
            break;
        }
    }
}

#endif
