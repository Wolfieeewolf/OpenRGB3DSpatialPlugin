// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftSubEffect3D.h"
#include "MinecraftGame.h"
#include "Game/GameTelemetryBridge.h"
#include "GpuRoomGridOverlay.h"

#include <algorithm>
#include <chrono>

MinecraftSubEffect3D::MinecraftSubEffect3D(std::uint32_t channels, const char* effect_title, QWidget* parent)
    : SpatialEffect3D(parent),
      channels_(channels),
      effect_title_(effect_title)
{
    effect_intensity = 85;
    effect_sharpness = 0;
    effect_smoothing = 0;
}

EffectInfo3D MinecraftSubEffect3D::BaseMinecraftEffectInfo() const
{
    EffectInfo3D info{};
    info.effect_name = effect_title_;
    info.effect_description = "";
    info.category = "Game";
    info.is_reversible = false;
    info.supports_random = false;
    info.max_speed = 200;
    info.min_speed = 0;
    info.user_colors = 1;
    info.has_custom_settings = true;
    info.needs_3d_origin = true;
    info.use_size_parameter = false;
    info.show_speed_control = false;
    info.show_brightness_control = true;
    info.show_frequency_control = false;
    info.show_size_control = false;
    info.show_color_controls = false;
    info.show_surface_control = false;
    info.show_fps_control = false;
    info.show_detail_control = false;
    return info;
}

void MinecraftSubEffect3D::ApplyControlVisibility()
{
    SpatialEffect3D::ApplyControlVisibility();
    MinecraftGame::ApplyFabricGameEffectChrome(this);
}

QString MinecraftSubEffect3D::CardStatusText(int& level) const
{
    const unsigned long long now_ms = (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    const unsigned long long last_ms = std::max(GameTelemetryBridge::GetTelemetrySnapshot().last_event_ms,
                                                GameTelemetryBridge::GetLiveRates().room_last_ms);
    if(last_ms == 0)
    {
        level = 2;
        return tr("Waiting for the mod");
    }
    if(now_ms > last_ms && now_ms - last_ms > 5000)
    {
        level = 2;
        return tr("Mod quiet");
    }
    level = 1;
    return tr("Mod linked");
}

void MinecraftSubEffect3D::SetupCustomUI(QWidget* parent)
{
    QWidget* w = MinecraftGame::CreateEffectWidget(parent,
                                                   QString::fromUtf8(effect_title_),
                                                   mc_settings_,
                                                   channels_,
                                                   [this]() { emit ParametersChanged(); });
    AddWidgetToParent(w, parent);
}

nlohmann::json MinecraftSubEffect3D::SaveMinecraftJson() const
{
    nlohmann::json mc;
    MinecraftGame::SettingsToJson(mc_settings_, mc);
    return mc;
}

void MinecraftSubEffect3D::LoadMinecraftJson(const nlohmann::json& settings)
{
    if(settings.is_object())
    {
        MinecraftGame::SettingsFromJson(settings, mc_settings_);
    }
}

nlohmann::json MinecraftSubEffect3D::SaveSettings() const
{
    nlohmann::json j = SpatialEffect3D::SaveSettings();
    j["minecraft"] = SaveMinecraftJson();
    return j;
}

void MinecraftSubEffect3D::LoadSettings(const nlohmann::json& settings)
{
    SpatialEffect3D::LoadSettings(settings);
    if(settings.contains("minecraft") && settings["minecraft"].is_object())
    {
        LoadMinecraftJson(settings["minecraft"]);
    }
}

bool MinecraftSubEffect3D::IsPointOnActiveSurface(float, float, float, const GridContext3D&) const
{
    return true;
}

bool MinecraftSubEffect3D::RequiresWorldSpaceCoordinates() const
{
    return false;
}

bool MinecraftSubEffect3D::TryFillGpuRoomGridOverlayLayer(GpuRoomGridOverlayLayer& out,
                                                          const GridContext3D& grid,
                                                          float /*time_sec*/)
{
    if(!OverlayLayerAbiOk(out))
    {
        return false; /* caller built against another layout — skip, never overwrite */
    }
    FillLayer(out, grid, false);
    return true;
}

bool MinecraftSubEffect3D::FillLightsLayer(GpuRoomGridOverlayLayer& out, const GridContext3D& grid, float /*time_sec*/)
{
    FillLayer(out, grid, true);
    return true;
}

void MinecraftSubEffect3D::FillLayer(GpuRoomGridOverlayLayer& out, const GridContext3D& grid, bool for_lights)
{
    out = GpuRoomGridOverlayLayer{};
    out.kind = GpuRoomGridOverlayLayer::KindMinecraft;
    FillOverlayVolumeFrame(out, grid);
    const Vector3D origin = GetEffectOriginGrid(grid);
    const GameTelemetryBridge::TelemetrySnapshot& t =
        MinecraftGame::PrepareRenderFrame(grid, mc_settings_, channels_, origin.x, origin.y, origin.z);
    MinecraftGame::FillLayer(out, t, grid, mc_settings_, channels_, origin.x, origin.y, origin.z, for_lights);
}

/** Which of its device's lights each one is, for bars along a device. */
std::vector<float> MinecraftSubEffect3D::DescribeLights(const LightSet& set, const GridContext3D& /*grid*/, float /*time_sec*/)
{
    std::vector<float> about;
    about.reserve(set.lights.size() * 4u);
    for(const LightSet::Light& light : set.lights)
    {
        about.insert(about.end(), {(float)light.index, (float)light.count, 0.0f, 0.0f});
    }
    return about;
}
