// SPDX-License-Identifier: GPL-2.0-or-later

#include "ScreenMirror.h"
#include "SpatialOffscreenGlPool.h"
#include "ScreenCaptureManager.h"
#include "ScreenCaptureDownscale.h"
#include "DisplayPlane3D.h"
#include "DisplayPlaneManager.h"
#include "DisplayPlaneCaptureCombo.h"
#include "DisplayPlaneCaptureUi.h"
#include "PluginUiUtils.h"
#include "EffectSliderPromote.h"
#include "ScreenMirrorMonitorPanel.h"
#include "PluginCardSection.h"
#include "ScreenMirror_Internal.h"
#include "EffectListManager3D.h"
#include "PlayerEngines.h"
#include "ui_ScreenMirrorCapturePanel.h"
#include "ui_ScreenMirrorEffectShell.h"

#include <QString>
#include <algorithm>

void RegisterScreenMirrorEngine()
{
    EffectListManager3D::get()->RegisterEffect(
        "ScreenMirror",
        "Screen Mirror",
        "Ambilight",
        "",
        "",
        []() { return new ScreenMirror; },
        SpatialEffectSettingsLayout::CustomOnly);
}

ScreenMirror::ScreenMirror(QWidget* parent)
    : SpatialEffect3D(parent)
    , capture_quality(5)
    , capture_quality_combo(nullptr)
    , capture_backend_mode(0)
    , capture_backend_combo(nullptr)
    , monitor_status_label(nullptr)
    , monitor_help_label(nullptr)
    , monitors_container(nullptr)
    , monitors_layout(nullptr)
    , monitor_select_combo(nullptr)
    , monitor_stack(nullptr)
    , in_parameter_change_(false)
    , frame_cache_refresh_ms_(0)
    , frame_cache_last_render_seq_(0)
    , tick_scale_mm_(10.0f)
    , smooth_ms_(0.0f)
{
}

ScreenMirror::~ScreenMirror()
{
    if(SpatialOffscreenGlPool::hostContextReady())
    {
        SpatialOffscreenGlPool::Session gl;
        if(gl)
        {
            overlay_handoff_.destroy();
        }
    }
}

EffectInfo3D ScreenMirror::GetEffectInfo() const
{
    EffectInfo3D info           = {};
    info.effect_name            = "Screen Mirror";
    info.effect_description =
        "Extends display colours into the room as a convex glow from the glass — "
        "ambilight fill for the whole grid, not a flat slab.";
    info.category               = "Ambilight";
    info.effect_type            = SPATIAL_EFFECT_SCREEN_MIRROR;
    info.is_reversible          = false;
    info.supports_random        = false;
    info.max_speed = 200;
    info.min_speed              = 0;
    info.user_colors            = 0;
    info.has_custom_settings    = true;
    info.needs_3d_origin        = false;
    info.needs_direction        = false;
    info.needs_frequency        = false;
    info.use_size_parameter     = false;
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

void ScreenMirror::OnScreenPreviewChanged()
{
    bool any_enabled = false;
    for(std::map<std::string, MonitorSettings>::iterator it = monitor_settings.begin();
        it != monitor_settings.end() && !any_enabled;
        ++it)
    {
        if(it->second.show_screen_preview && it->second.enabled)
        {
            any_enabled = true;
        }
    }
    emit ScreenPreviewChanged(any_enabled);
}

void ScreenMirror::OnCalibrationPatternChanged()
{
    bool any_enabled = false;
    for(std::map<std::string, MonitorSettings>::iterator it = monitor_settings.begin();
        it != monitor_settings.end() && !any_enabled;
        ++it)
    {
        if(it->second.show_calibration_pattern && it->second.enabled)
        {
            any_enabled = true;
        }
    }
    emit CalibrationPatternChanged(any_enabled);
    
    for(std::map<std::string, MonitorSettings>::iterator it = monitor_settings.begin();
        it != monitor_settings.end();
        ++it)
    {
        MonitorSettings& settings = it->second;
        if(settings.capture_area_preview)
        {
            settings.capture_area_preview->update();
        }
    }
}

bool ScreenMirror::ShouldShowCalibrationPattern(const std::string& plane_name) const
{
    std::map<std::string, MonitorSettings>::const_iterator it = monitor_settings.find(plane_name);
    if(it != monitor_settings.end())
    {
        const MonitorSettings& m = it->second;
        const bool row_on = m.group_box ? m.group_box->isChecked() : m.enabled;
        return m.show_calibration_pattern && row_on;
    }
    return false;
}

bool ScreenMirror::ShouldShowScreenPreview(const std::string& plane_name) const
{
    std::map<std::string, MonitorSettings>::const_iterator it = monitor_settings.find(plane_name);
    if(it != monitor_settings.end())
    {
        const MonitorSettings& m = it->second;
        const bool row_on = m.group_box ? m.group_box->isChecked() : m.enabled;
        return m.show_screen_preview && row_on;
    }
    return false;
}
