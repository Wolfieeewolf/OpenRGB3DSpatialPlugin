// SPDX-License-Identifier: GPL-2.0-or-later

#include "ScreenMirror.h"
#include "EffectListManager3D.h"
#include "PlayerEngines.h"

#include <QGroupBox>
#include <QString>


void RegisterScreenMirrorEngine()
{
    EffectListManager3D::get()->RegisterEffect({
        "ScreenMirror",
        "Screen Mirror",
        "Ambilight",
        "",
        "",
        []() { return new ScreenMirror; },
        SpatialEffectSettingsLayout::CustomOnly});
}

ScreenMirror::ScreenMirror(QWidget* parent)
    : SpatialEffect3D(parent)
{
}

EffectInfo3D ScreenMirror::GetEffectInfo() const
{
    EffectInfo3D info           = {};
    info.effect_name            = "Screen Mirror";
    info.category               = "Ambilight";
    info.keeps_own_origin        = true; /* display plane centres */
    info.show_room_output_control = false;

    info.show_color_controls    = false;
    info.show_speed_control     = false;
    info.show_brightness_control = false;
    info.show_frequency_control = false;
    info.show_size_control      = false;

    return info;
}

QString ScreenMirror::CardStatusText(int& level) const
{
    if(ScreenCaptureManager::Instance().IsCaptureSessionActive())
    {
        level = 1;
        return tr("Capturing");
    }
    level = 0;
    return tr("Not capturing");
}

bool ScreenMirror::MonitorSettings::IsOn() const
{
    return widgets.group_box ? widgets.group_box->isChecked() : enabled;
}

bool ScreenMirror::ShouldShowCalibrationPattern(const std::string& plane_name) const
{
    const std::map<std::string, MonitorSettings>::const_iterator it = monitor_settings.find(plane_name);
    return it != monitor_settings.end() && it->second.show_calibration_pattern && it->second.IsOn();
}

bool ScreenMirror::ShouldShowScreenPreview(const std::string& plane_name) const
{
    const std::map<std::string, MonitorSettings>::const_iterator it = monitor_settings.find(plane_name);
    return it != monitor_settings.end() && it->second.show_screen_preview && it->second.IsOn();
}
