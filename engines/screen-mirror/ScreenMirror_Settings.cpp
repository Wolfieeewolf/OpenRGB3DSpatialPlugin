// SPDX-License-Identifier: GPL-2.0-or-later

#include "ScreenMirror_Internal.h"
#include "CaptureZonesWidget.h"
#include "EffectSliderPromote.h"
#include "ScreenCaptureSize.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QSignalBlocker>
#include <QSlider>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

nlohmann::json ScreenMirror::SaveSettings() const
{
    nlohmann::json settings;
    settings["capture_quality"] = capture_quality;
    settings["capture_backend_mode"] = capture_backend_mode;
    nlohmann::json monitors = nlohmann::json::object();
    for(std::map<std::string, MonitorSettings>::const_iterator it = monitor_settings.begin();
        it != monitor_settings.end();
        ++it)
    {
        const MonitorSettings& mon_settings = it->second;
        nlohmann::json mon;
        mon["enabled"] = mon_settings.enabled;
        mon["scale_inverted"] = mon_settings.scale_inverted;
        mon["black_bar_link_vertical"] = mon_settings.black_bar_link_vertical;
        mon["black_bar_link_horizontal"] = mon_settings.black_bar_link_horizontal;
        mon["wave_time_to_edge_sec"] = mon_settings.wave_time_to_edge_sec;
        mon["show_calibration_pattern"] = mon_settings.show_calibration_pattern;
        mon["show_screen_preview"] = mon_settings.show_screen_preview;
        for(const SliderSetting& s : kSliderSettings)
        {
            mon[s.key] = mon_settings.*s.value;
        }

        nlohmann::json zones_array = nlohmann::json::array();
        for(const CaptureZone& zone : mon_settings.capture_zones)
        {
            nlohmann::json zone_json;
            zone_json["u_min"] = zone.u_min;
            zone_json["u_max"] = zone.u_max;
            zone_json["v_min"] = zone.v_min;
            zone_json["v_max"] = zone.v_max;
            zone_json["enabled"] = zone.enabled;
            zone_json["name"] = zone.name;
            zones_array.push_back(zone_json);
        }
        mon["capture_zones"] = zones_array;
        monitors[it->first] = mon;
    }
    settings["monitor_settings"] = monitors;

    return settings;
}

/** Without telling the effect. */
static void ShowChecked(QCheckBox* box, bool checked)
{
    if(box)
    {
        const QSignalBlocker blocker(box);
        box->setChecked(checked);
    }
}

void ScreenMirror::SyncMonitorSettingsToUI(MonitorSettings& msettings)
{
    if(msettings.wave_time_to_edge_sec > 0.0f)
    {
        msettings.propagation_speed_mm_per_ms = 0.0f;
    }
    MonitorSettings::Widgets& w = msettings.widgets;
    if(!w.group_box)
    {
        return;
    }
    {
        const QSignalBlocker blocker(w.group_box);
        w.group_box->setChecked(msettings.enabled);
    }
    for(const SliderSetting& s : kSliderSettings)
    {
        SyncEffectSliderValue(w.*s.slider, (int)std::lround(msettings.*s.value * s.scale));
    }
    SyncEffectDoubleSpinValue(w.wave_time_to_edge, (double)msettings.wave_time_to_edge_sec);
    ShowChecked(w.scale_invert, msettings.scale_inverted);
    ShowChecked(w.black_bar_link_vertical, msettings.black_bar_link_vertical);
    ShowChecked(w.black_bar_link_horizontal, msettings.black_bar_link_horizontal);
    ShowChecked(w.calibration_pattern, msettings.show_calibration_pattern);
    SyncCalibrationChrome(w.calibration_pattern);
    ShowChecked(w.screen_preview, msettings.show_screen_preview);
    if(w.zones)
    {
        w.zones->Refresh();
    }
}

void ScreenMirror::LoadSettings(const nlohmann::json& settings)
{
    if(settings.contains("capture_quality"))
    {
        capture_quality = ScreenMirrorClampQuality(settings["capture_quality"].get<int>());
        SelectCaptureQualityCombo(capture_quality);
    }
    if(settings.contains("capture_backend_mode"))
    {
        capture_backend_mode = std::clamp(settings["capture_backend_mode"].get<int>(), 0, 2);
        if(capture_backend_combo)
        {
            capture_backend_combo->setCurrentIndex(capture_backend_mode);
        }
        ScreenCaptureManager::Instance().SetWindowsCaptureBackendMode(capture_backend_mode);
    }

    if(!settings.contains("monitor_settings"))
    {
        return;
    }

    const MonitorSettings defaults;
    const nlohmann::json& monitors = settings["monitor_settings"];
    for(nlohmann::json::const_iterator it = monitors.begin(); it != monitors.end(); ++it)
    {
        const nlohmann::json& saved = it.value();
        const bool had_entry = monitor_settings.count(it.key()) != 0;
        MonitorSettings& mon = monitor_settings[it.key()];
        if(!had_entry && !saved.contains("enabled"))
        {
            DisplayPlane3D* const plane = FindDisplayPlaneByName(it.key());
            mon.enabled = plane && DefaultMonitorEnabledForPlane(plane);
        }
        mon.enabled = saved.value("enabled", mon.enabled);

        for(const SliderSetting& s : kSliderSettings)
        {
            mon.*s.value = std::clamp(saved.value(s.key, defaults.*s.value), s.low / s.scale, s.high / s.scale);
        }
        mon.scale_inverted            = saved.value("scale_inverted", defaults.scale_inverted);
        mon.black_bar_link_vertical   = saved.value("black_bar_link_vertical", defaults.black_bar_link_vertical);
        mon.black_bar_link_horizontal = saved.value("black_bar_link_horizontal", defaults.black_bar_link_horizontal);
        mon.wave_time_to_edge_sec     = std::clamp(saved.value("wave_time_to_edge_sec", defaults.wave_time_to_edge_sec), 0.0f, 10.0f);
        mon.show_calibration_pattern  = saved.value("show_calibration_pattern", defaults.show_calibration_pattern);
        mon.show_screen_preview       = saved.value("show_screen_preview", defaults.show_screen_preview);

        mon.capture_zones.clear();
        for(const nlohmann::json& saved_zone : saved.value("capture_zones", nlohmann::json::array()))
        {
            if(mon.capture_zones.size() >= kMaxCaptureZonesPerMonitor)
            {
                break;
            }
            CaptureZone zone;
            zone.u_min   = std::clamp(saved_zone.value("u_min", 0.0f), 0.0f, 1.0f);
            zone.u_max   = std::clamp(saved_zone.value("u_max", 1.0f), 0.0f, 1.0f);
            zone.v_min   = std::clamp(saved_zone.value("v_min", 0.0f), 0.0f, 1.0f);
            zone.v_max   = std::clamp(saved_zone.value("v_max", 1.0f), 0.0f, 1.0f);
            zone.enabled = saved_zone.value("enabled", true);
            zone.name    = saved_zone.value("name", std::string("Zone")).substr(0, kMaxCaptureZoneNameChars);
            if(zone.u_min > zone.u_max)
            {
                std::swap(zone.u_min, zone.u_max);
            }
            if(zone.v_min > zone.v_max)
            {
                std::swap(zone.v_min, zone.v_max);
            }
            mon.capture_zones.push_back(zone);
        }
        if(mon.capture_zones.empty())
        {
            mon.capture_zones = defaults.capture_zones;
        }
    }

    for(std::map<std::string, MonitorSettings>::iterator it = monitor_settings.begin();
        it != monitor_settings.end();
        ++it)
    {
        SyncMonitorSettingsToUI(it->second);
    }

    RefreshMonitorStatus();
    OnParameterChanged();
}

void ScreenMirror::OnParameterChanged()
{
    if(in_parameter_change_)
    {
        return;
    }
    in_parameter_change_ = true;

    for(std::map<std::string, MonitorSettings>::iterator it = monitor_settings.begin();
        it != monitor_settings.end();
        ++it)
    {
        MonitorSettings& settings = it->second;
        const MonitorSettings::Widgets& w = settings.widgets;
        if(!w.group_box)
        {
            continue;
        }
        settings.enabled = w.group_box->isChecked();
        for(const SliderSetting& s : kSliderSettings)
        {
            if(const QSlider* const slider = w.*s.slider)
            {
                settings.*s.value = (float)slider->value() / s.scale;
            }
        }
        settings.scale_inverted            = w.scale_invert->isChecked();
        settings.black_bar_link_vertical   = w.black_bar_link_vertical->isChecked();
        settings.black_bar_link_horizontal = w.black_bar_link_horizontal->isChecked();
        settings.wave_time_to_edge_sec     = (float)w.wave_time_to_edge->value();
        settings.show_calibration_pattern  = w.calibration_pattern->isChecked();
        settings.show_screen_preview       = w.screen_preview->isChecked();
        if((settings.show_calibration_pattern || settings.show_screen_preview) && !settings.enabled)
        {
            const QSignalBlocker block(w.group_box);
            w.group_box->setChecked(true);
            settings.enabled = true;
        }
        w.zones->update();
    }

    UpdateStatusText();

    emit ParametersChanged();
    in_parameter_change_ = false;
}
