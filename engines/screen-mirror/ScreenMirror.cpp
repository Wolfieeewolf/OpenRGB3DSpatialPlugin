// SPDX-License-Identifier: GPL-2.0-or-later

#include "ScreenMirror_Internal.h"
#include "EffectListManager3D.h"
#include "PlayerEngines.h"

#include <QString>

#include <vector>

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

/** One display to begin with, and again in a room that has none of the displays added: the main one. */
void ScreenMirror::EnsureOneDisplay()
{
    const std::vector<DisplayPlane3D*> planes = DisplayPlaneManager::instance()->GetDisplayPlanes();
    DisplayPlane3D* main_display = nullptr;
    for(DisplayPlane3D* plane : planes)
    {
        if(!plane)
        {
            continue;
        }
        if(monitor_settings.count(plane->GetName()) != 0)
        {
            return;
        }
        if(!main_display || (!CaptureSourceIdIsPrimary(main_display->GetCaptureSourceId())
                             && CaptureSourceIdIsPrimary(plane->GetCaptureSourceId())))
        {
            main_display = plane;
        }
    }
    if(main_display)
    {
        monitor_settings.emplace(main_display->GetName(), MonitorSettings());
    }
}

bool ScreenMirror::ShouldShowCalibrationPattern(const std::string& plane_name) const
{
    const std::map<std::string, MonitorSettings>::const_iterator it = monitor_settings.find(plane_name);
    return it != monitor_settings.end() && it->second.show_calibration_pattern && it->second.enabled;
}

bool ScreenMirror::ShouldShowScreenPreview(const std::string& plane_name) const
{
    const std::map<std::string, MonitorSettings>::const_iterator it = monitor_settings.find(plane_name);
    return it != monitor_settings.end() && it->second.show_screen_preview && it->second.enabled;
}
