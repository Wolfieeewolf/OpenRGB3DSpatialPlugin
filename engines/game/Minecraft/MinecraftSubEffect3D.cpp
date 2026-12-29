// SPDX-License-Identifier: GPL-2.0-or-later

#include "MinecraftSubEffect3D.h"
#include "EffectListManager3D.h"
#include "MinecraftGame.h"
#include "PlayerEngines.h"
#include "PluginCardSection.h"
#include "Game/GameTelemetryBridge.h"
#include "GpuRoomGridOverlay.h"

#include <algorithm>
#include <chrono>

void RegisterMinecraftEffects()
{
    struct Entry
    {
        const char* class_name;
        const char* title;
        MinecraftGame::Shows shows;
    };
    static const Entry kEntries[] = {
        {"MinecraftHealth", "Health", MinecraftGame::Shows::Health},
        {"MinecraftHunger", "Hunger", MinecraftGame::Shows::Hunger},
        {"MinecraftAir", "Air", MinecraftGame::Shows::Air},
        {"MinecraftDurability", "Durability", MinecraftGame::Shows::Durability},
        {"MinecraftDamage", "Damage flash", MinecraftGame::Shows::Damage},
        {"MinecraftRoomAmbilight", "Room Ambilight", MinecraftGame::Shows::RoomAmbilight},
    };
    for(const Entry& entry : kEntries)
    {
        EffectListManager3D::get()->RegisterEffect({
            entry.class_name, entry.title, "Game", "minecraft", "Minecraft",
            [entry]() { return new MinecraftSubEffect3D(entry.shows, entry.title); }});
    }
}

MinecraftSubEffect3D::MinecraftSubEffect3D(MinecraftGame::Shows shows, const char* effect_title)
    : shows_(shows)
    , effect_title_(effect_title)
{
    effect_intensity = 85;
    effect_sharpness = 0;
    effect_smoothing = 0;
}

EffectInfo3D MinecraftSubEffect3D::GetEffectInfo() const
{
    EffectInfo3D info{};
    info.effect_name = effect_title_;
    info.category = "Game";
    info.show_speed_control = false;
    info.show_brightness_control = true;
    info.show_frequency_control = false;
    info.show_size_control = false;
    info.show_color_controls = false;
    info.show_surface_control = false;
    info.show_fps_control = false;
    info.show_detail_control = false;
    /* The others are the same wherever they come from. */
    info.keeps_own_origin = shows_ != MinecraftGame::Shows::Damage && shows_ != MinecraftGame::Shows::RoomAmbilight;
    return info;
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
                                                   mc_settings_,
                                                   shows_,
                                                   [this]() { emit ParametersChanged(); });
    AddWidgetToParent(w, parent);
    /* The panel brings its own sections. */
    if(PluginCardSection* const wrapper = qobject_cast<PluginCardSection*>(effect_specific_section))
    {
        wrapper->setFlat(true);
    }
}

nlohmann::json MinecraftSubEffect3D::SaveSettings() const
{
    nlohmann::json j = SpatialEffect3D::SaveSettings();
    MinecraftGame::SettingsToJson(mc_settings_, j["minecraft"]);
    return j;
}

void MinecraftSubEffect3D::LoadSettings(const nlohmann::json& settings)
{
    SpatialEffect3D::LoadSettings(settings);
    if(settings.contains("minecraft") && settings["minecraft"].is_object())
    {
        MinecraftGame::SettingsFromJson(settings["minecraft"], mc_settings_);
    }
}

bool MinecraftSubEffect3D::IsPointOnActiveSurface(float, float, float, const GridContext3D&) const
{
    return true;
}

bool MinecraftSubEffect3D::TryFillGpuRoomGridOverlayLayer(GpuRoomGridOverlayLayer& out,
                                                          const GridContext3D& grid,
                                                          float /*time_sec*/)
{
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
        MinecraftGame::PrepareRenderFrame(grid, mc_settings_, shows_, origin.x, origin.y, origin.z);
    MinecraftGame::FillLayer(out, t, grid, mc_settings_, shows_, origin.x, origin.y, origin.z, for_lights);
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
