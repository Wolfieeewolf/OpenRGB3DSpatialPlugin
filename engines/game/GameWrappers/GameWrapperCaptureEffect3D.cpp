// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCaptureEffect3D.h"
#include "EffectSliderPromote.h"
#include "Game/AmbxHapticsOutput.h"
#include "Game/GameLightingBridge.h"
#include "Game/GameLightingFormat.h"
#include "GpuRoomGridOverlay.h"
#include "SpatialOffscreenGlPool.h"

#include <QCheckBox>
#include <QSignalBlocker>
#include <algorithm>
#include <chrono>
#include <map>
#include <string>
#include <vector>

REGISTER_EFFECT_3D(GameWrapperCaptureEffect3D);


static bool IsValidSpatialTarget(int value)
{
    return value >= static_cast<int>(GameWrapperCapture::TargetDevice::WholeRoom) &&
           value <= static_cast<int>(GameWrapperCapture::TargetDevice::Right);
}

static void PickToJson(const GameWrapperCapture::LightPick& pick, nlohmann::json& out)
{
    nlohmann::json targets = nlohmann::json::array();
    for(GameWrapperCapture::TargetDevice t : pick.ListedSpatialTargets())
    {
        targets.push_back(static_cast<int>(t));
    }
    nlohmann::json controllers = nlohmann::json::array();
    for(const std::string& key : pick.controllers)
    {
        if(!key.empty() && key.size() <= 512)
        {
            controllers.push_back(key);
        }
    }
    out["targets"] = targets;
    out["controllers"] = controllers;
}

static void PickFromJson(const nlohmann::json& d, GameWrapperCapture::LightPick& pick)
{
    pick.ClearDestinations();
    if(d.contains("targets") && d["targets"].is_array())
    {
        for(const nlohmann::json& t : d["targets"])
        {
            if(t.is_number_integer() && IsValidSpatialTarget(t.get<int>()))
            {
                pick.SetTarget(static_cast<GameWrapperCapture::TargetDevice>(t.get<int>()), true);
            }
        }
    }
    if(d.contains("controllers") && d["controllers"].is_array())
    {
        constexpr std::size_t kMaxControllers = 256;
        for(const nlohmann::json& c : d["controllers"])
        {
            if(!c.is_string() || pick.controllers.size() >= kMaxControllers)
            {
                continue;
            }
            const std::string key = c.get<std::string>();
            if(!key.empty() && key.size() <= 512)
            {
                pick.SetController(key, true);
            }
        }
    }
    pick.targets &= GameWrapperCapture::kSpatialDestinationBits;
}

static nlohmann::json DeviceMapToJson(const GameWrapperCapture::DeviceMapArray& devices)
{
    nlohmann::json arr = nlohmann::json::array();
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        nlohmann::json d = {{"enabled", devices[i].enabled}, {"chosen", devices[i].chosen}};
        PickToJson(devices[i], d);
        if(devices[i].HasAnyLinkSlot())
        {
            nlohmann::json link_arr = nlohmann::json::array();
            for(const GameWrapperCapture::LightPick& slot : devices[i].link_slots)
            {
                nlohmann::json js = nlohmann::json::object();
                PickToJson(slot, js);
                link_arr.push_back(js);
            }
            d["link_slots"] = link_arr;
        }
        arr.push_back(d);
    }
    return arr;
}

static void DeviceMapFromJson(const nlohmann::json& arr, GameWrapperCapture::DeviceMapArray& devices)
{
    if(!arr.is_array())
    {
        return;
    }
    const std::uint8_t link = static_cast<std::uint8_t>(GameLightingFormat::DeviceId::ChromaLink);
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount && i < arr.size(); ++i)
    {
        const nlohmann::json& d = arr[i];
        if(!d.is_object())
        {
            continue;
        }
        devices[i].enabled = d.value("enabled", devices[i].enabled);
        devices[i].ClearDestinations();
        PickFromJson(d, devices[i]);
        if(d.contains("link_slots") && d["link_slots"].is_array())
        {
            const nlohmann::json& link_arr = d["link_slots"];
            for(std::size_t k = 0; k < GameWrapperCapture::kChromaLinkSlots && k < link_arr.size(); ++k)
            {
                if(link_arr[k].is_object())
                {
                    PickFromJson(link_arr[k], devices[i].link_slots[k]);
                }
            }
        }
        /* Older saves spread Chroma Link over one pick: it becomes link 1 (the base colour). */
        if(i == link && devices[i].LightPick::HasAnyDestination())
        {
            if(!devices[i].HasAnyLinkSlot())
            {
                devices[i].link_slots[0] = static_cast<const GameWrapperCapture::LightPick&>(devices[i]);
            }
            devices[i].LightPick::ClearDestinations();
        }
        /* Older saves have no "chosen": lights in the map were picked, an empty one never was. */
        devices[i].chosen = d.value("chosen", devices[i].HasAnyDestination());
    }
}


/* Constructor lives in ui/effects/GameWrapperCaptureEffect3D_UI.cpp — unique_ptr<Ui::…>
 * members need a complete type in any TU that defines ctor/dtor (MSVC incomplete-type). */

EffectInfo3D GameWrapperCaptureEffect3D::GetEffectInfo() const
{
    EffectInfo3D info{};
    info.effect_name = "Game wrapper capture";
    info.effect_description =
        "Shows the lighting of amBX, Razer Chroma, Logitech, Alienware LightFX and Corsair iCUE games "
        "on your own lights. Copy our file into the game's folder first.";
    info.category = "Game";
    info.effect_type = SPATIAL_EFFECT_FOLDER_VOLUME;
    info.is_reversible = false;
    info.supports_random = false;
    info.max_speed = 200;
    info.min_speed = 0;
    info.user_colors = 0;
    info.has_custom_settings = true;
    info.needs_3d_origin = true;
    info.needs_direction = false;
    info.needs_frequency = false;
    info.use_size_parameter = false;
    info.show_speed_control = false;
    info.show_brightness_control = true;
    info.show_frequency_control = false;
    info.show_detail_control = false;
    info.show_size_control = false;
    info.show_scale_control = false;
    info.show_fps_control = false;
    info.show_color_controls = false;
    info.show_surface_control = false;
    info.show_position_offset_control = false;
    return info;
}

void GameWrapperCaptureEffect3D::ApplyControlVisibility()
{
    SpatialEffect3D::ApplyControlVisibility();
    if(speed_slider)
    {
        speed_slider->hide();
    }
    if(speed_label)
    {
        speed_label->hide();
    }
}

/* 2: sharpness 0 means "no change" (it was 100). */
static const int kSettingsVersion = 2;

nlohmann::json GameWrapperCaptureEffect3D::SaveSettings() const
{
    nlohmann::json j = SpatialEffect3D::SaveSettings();
    nlohmann::json& g = j["game_wrapper_capture"];
    g["version"] = kSettingsVersion;
    g["max_blend"] = capture_settings_.max_blend;
    g["active_game"] = capture_settings_.active_game;
    g["devices"] = DeviceMapToJson(capture_settings_.devices);
    for(int i = 0; i < AmbxHapticsOutput::kOutputCount; ++i)
    {
        const AmbxHapticsOutput::Place p = AmbxHapticsOutput::GetPlace(i);
        g["feel_outputs"][AmbxHapticsOutput::kOutputKey[i]] = {{"spot", p.spot}, {"strength", p.strength}};
    }

    nlohmann::json profiles = nlohmann::json::object();
    for(const std::pair<const std::string, GameWrapperCapture::DeviceMapArray>& kv : capture_settings_.game_profiles)
    {
        profiles[kv.first] = DeviceMapToJson(kv.second);
    }
    if(!capture_settings_.active_game.empty())
    {
        profiles[capture_settings_.active_game] = DeviceMapToJson(capture_settings_.devices);
    }
    g["game_profiles"] = profiles;

    nlohmann::json prefs = nlohmann::json::object();
    for(const std::pair<const std::string, std::string>& kv : capture_settings_.preferred_system)
    {
        if(kv.first.empty() || kv.second.empty())
            continue;
        const std::string id = GameWrapperCapture::NormalizePreferredSystemId(kv.second);
        if(id == "auto")
            continue;
        prefs[kv.first] = id;
    }
    g["preferred_system"] = prefs;

    nlohmann::json pins = nlohmann::json::object();
    for(const std::pair<const std::string, GameWrapperCapture::AmbxPin>& kv : capture_settings_.ambx_pins)
    {
        if(kv.second.IsDefault())
            continue;
        pins[kv.first] = {{"zone", kv.second.zone},
                          {"lightfx", kv.second.lightfx},
                          {"enabled", kv.second.enabled},
                          {"brightness", kv.second.brightness}};
    }
    g["ambx_pins"] = pins;
    return j;
}

void GameWrapperCaptureEffect3D::LoadSettings(const nlohmann::json& settings)
{
    SpatialEffect3D::LoadSettings(settings);
    if(!settings.contains("game_wrapper_capture") || !settings["game_wrapper_capture"].is_object())
    {
        return;
    }
    const nlohmann::json& g = settings["game_wrapper_capture"];
    if(g.value("version", 1) < 2 && effect_sharpness == 100)
    {
        /* Older layers were saved with 100 meaning "no change"; it is now the strongest setting. */
        effect_sharpness = 0;
        SyncEffectSliderValue(sharpness_slider, 0);
    }
    capture_settings_.max_blend = g.value("max_blend", capture_settings_.max_blend);
    capture_settings_.active_game =
        GameWrapperCapture::NormalizeGameKey(g.value("active_game", capture_settings_.active_game));

    if(g.contains("feel_outputs") && g["feel_outputs"].is_object())
    {
        const nlohmann::json& outputs = g["feel_outputs"];
        for(int i = 0; i < AmbxHapticsOutput::kOutputCount; ++i)
        {
            const char* key = AmbxHapticsOutput::kOutputKey[i];
            if(!outputs.contains(key) || !outputs[key].is_object())
                continue;
            const nlohmann::json& o = outputs[key];
            AmbxHapticsOutput::Place p = AmbxHapticsOutput::GetPlace(i);
            if(o.contains("spot") && o["spot"].is_number_integer())
                p.spot = o["spot"].get<int>();
            if(o.contains("strength") && o["strength"].is_number_integer())
                p.strength = o["strength"].get<int>();
            AmbxHapticsOutput::SetPlace(i, p);
        }
        ShowFeelPlaces();
    }
    if(g.contains("devices"))
    {
        DeviceMapFromJson(g["devices"], capture_settings_.devices);
    }

    capture_settings_.ambx_pins.clear();
    if(g.contains("ambx_pins") && g["ambx_pins"].is_object())
    {
        constexpr std::size_t kMaxPins = 512;
        for(nlohmann::json::const_iterator it = g["ambx_pins"].begin();
            it != g["ambx_pins"].end() && capture_settings_.ambx_pins.size() < kMaxPins;
            ++it)
        {
            if(!it.value().is_object() || it.key().empty() || it.key().size() > 512)
                continue;
            GameWrapperCapture::AmbxPin pin;
            const int zone = it.value().value("zone", -1);
            pin.zone = (zone >= 0 && zone < 9) ? zone : -1;
            const int lightfx = it.value().value("lightfx", -1);
            pin.lightfx = (lightfx >= 0 && lightfx < 27) ? lightfx : -1;
            pin.enabled = it.value().value("enabled", true);
            pin.brightness = std::clamp(it.value().value("brightness", 100), 0, 100);
            if(!pin.IsDefault())
                capture_settings_.ambx_pins[it.key()] = pin;
        }
    }

    ambx_pins_sig_.clear();

    capture_settings_.game_profiles.clear();
    if(g.contains("game_profiles") && g["game_profiles"].is_object())
    {
        constexpr std::size_t kMaxProfiles = 64;
        for(nlohmann::json::const_iterator it = g["game_profiles"].begin();
            it != g["game_profiles"].end() && capture_settings_.game_profiles.size() < kMaxProfiles;
            ++it)
        {
            const std::string key = GameWrapperCapture::NormalizeGameKey(it.key());
            if(key.empty() || key.size() > 96)
            {
                continue;
            }
            GameWrapperCapture::DeviceMapArray map{};
            DeviceMapFromJson(it.value(), map);
            capture_settings_.game_profiles[key] = map;
        }
    }
    if(!capture_settings_.active_game.empty())
    {
        const std::map<std::string, GameWrapperCapture::DeviceMapArray>::iterator it =
            capture_settings_.game_profiles.find(capture_settings_.active_game);
        if(it != capture_settings_.game_profiles.end())
        {
            capture_settings_.devices = it->second;
        }
        else
        {
            capture_settings_.game_profiles[capture_settings_.active_game] = capture_settings_.devices;
        }
    }

    capture_settings_.preferred_system.clear();
    if(g.contains("preferred_system") && g["preferred_system"].is_object())
    {
        constexpr std::size_t kMaxPrefs = 64;
        for(nlohmann::json::const_iterator it = g["preferred_system"].begin();
            it != g["preferred_system"].end() && capture_settings_.preferred_system.size() < kMaxPrefs;
            ++it)
        {
            const std::string key = GameWrapperCapture::PreferredGameKey(it.key());
            if(key.empty() || key.size() > 96 || !it.value().is_string())
                continue;
            const std::string id = GameWrapperCapture::NormalizePreferredSystemId(it.value().get<std::string>());
            if(id == "auto")
                continue;
            capture_settings_.preferred_system[key] = id;
        }
    }
    GameWrapperCapture::PublishPreferredSystems(capture_settings_);

    if(max_blend_check_)
    {
        QSignalBlocker block(max_blend_check_);
        max_blend_check_->setChecked(capture_settings_.max_blend);
    }
    RefreshProfileGamesCombo();
    RefreshPreferredSystemCombo();
    RefreshMapRowWidgets();
}

static const GameLightingBridge::LightingSnapshot& SnapshotForRender(GameWrapperCapture::Settings& settings,
                                                                     bool& out_has_content)
{
    struct Cache
    {
        std::uint64_t rev = ~0ull;
        GameLightingBridge::LightingSnapshot sent; /* as the game sent it */
        GameLightingBridge::LightingSnapshot snap; /* faded, for the lights */
        bool fading = false;
        long long faded_ms = 0;
        const void* synced_for = nullptr;
        std::uint64_t synced_rev = ~0ull;
        long long synced_ms = 0;
    };
    static thread_local Cache cache;

    const std::uint64_t rev = GameLightingBridge::DataRevision();
    const long long now_ms = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count();
    constexpr long long kFadeStepMs = 5;
    const bool new_frame = rev != cache.rev;
    if(new_frame)
    {
        cache.sent = GameLightingBridge::GetSnapshot();
        cache.rev = rev;
    }
    if(new_frame || (cache.fading && now_ms - cache.faded_ms >= kFadeStepMs))
    {
        cache.snap = cache.sent;
        cache.fading = GameLightingBridge::BlendFrames(cache.snap, (unsigned long long)now_ms);
        cache.faded_ms = now_ms;
    }
    out_has_content = cache.snap.has_devices || cache.snap.has_ambx_aux ||
                      cache.snap.semantic_cue.present;
    if(!out_has_content)
        return cache.snap;

    if(cache.synced_for != &settings || cache.synced_rev != cache.rev || now_ms - cache.synced_ms >= 100)
    {
        GameWrapperCapture::SyncActiveGameProfile(settings, cache.sent.source);
        cache.synced_for = &settings;
        cache.synced_rev = cache.rev;
        cache.synced_ms = now_ms;
    }
    return cache.snap;
}

RGBColor GameWrapperCaptureEffect3D::CalculateColorGrid(float gx, float gy, float gz, float time, const GridContext3D& grid)
{
    bool has_content = false;
    const GameLightingBridge::LightingSnapshot& snap = SnapshotForRender(capture_settings_, has_content);
    if(!has_content)
        return (RGBColor)0x00000000;

    const Vector3D effect_origin = GetEffectOriginGrid(grid);
    return GameWrapperCapture::RenderColor(snap,
                                           gx,
                                           gy,
                                           gz,
                                           effect_origin.x,
                                           effect_origin.y,
                                           effect_origin.z,
                                           grid,
                                           capture_settings_,
                                           time);
}

bool GameWrapperCaptureEffect3D::TryFillGpuRoomGridOverlayLayer(GpuRoomGridOverlayLayer& out,
                                                                const GridContext3D& grid,
                                                                float time_sec)
{
    if(!OverlayLayerAbiOk(out))
    {
        return false;
    }

    /* Returning false on a dark frame kept the previous overlay layer forever. */
    bool has_content = false;
    const GameLightingBridge::LightingSnapshot& snap = SnapshotForRender(capture_settings_, has_content);

    /* n=20 matches action overlays; coarser grids hide amBX wedges. */
    constexpr int n = 20;
    std::vector<unsigned char> rgba((size_t)n * (size_t)n * (size_t)n * 4u, 0);
    if(has_content)
    {
        const Vector3D origin = GetEffectOriginGrid(grid);
        const float dx = (grid.max_x > grid.min_x) ? (grid.max_x - grid.min_x) : 1.f;
        const float dy = (grid.max_y > grid.min_y) ? (grid.max_y - grid.min_y) : 1.f;
        const float dz = (grid.max_z > grid.min_z) ? (grid.max_z - grid.min_z) : 1.f;
        for(int iz = 0; iz < n; ++iz)
        {
            const float gz = grid.min_z + ((float)iz + 0.5f) / (float)n * dz;
            for(int iy = 0; iy < n; ++iy)
            {
                const float gy = grid.min_y + ((float)iy + 0.5f) / (float)n * dy;
                for(int ix = 0; ix < n; ++ix)
                {
                    const float gx = grid.min_x + ((float)ix + 0.5f) / (float)n * dx;
                    const RGBColor c = GameWrapperCapture::RenderColor(snap,
                                                                      gx,
                                                                      gy,
                                                                      gz,
                                                                      origin.x,
                                                                      origin.y,
                                                                      origin.z,
                                                                      grid,
                                                                      capture_settings_,
                                                                      time_sec);
                    const std::size_t pix =
                        ((std::size_t)(iz * n + iy) * (std::size_t)n + (std::size_t)ix) * 4u;
                    rgba[pix + 0] = (unsigned char)RGBGetRValue(c);
                    rgba[pix + 1] = (unsigned char)RGBGetGValue(c);
                    rgba[pix + 2] = (unsigned char)RGBGetBValue(c);
                    rgba[pix + 3] = 255;
                }
            }
        }
    }

    out = GpuRoomGridOverlayLayer{};
    out.kind = GpuRoomGridOverlayLayer::KindVolumeAtlas;
    out.finish_mode = GpuRoomGridOverlayLayer::FinishRgb;
    out.atlas_n = n;
    FillOverlayVolumeFrame(out, grid);
    out.sample_room = true;

    if(SpatialOffscreenGlPool::hostContextReady())
    {
        SpatialOffscreenGlPool::Session gl;
        if(!gl)
        {
            return false;
        }
        room_overlay_handoff_.releaseDeferred();
        if(!room_overlay_handoff_.beginCompositeRgba8(n, n * n))
        {
            return false;
        }
        if(!room_overlay_handoff_.compositePlaneRgba8(rgba.data(), n, n * n, 0, 0, n, n * n))
        {
            return false;
        }
        if(room_overlay_handoff_.empty())
        {
            return false;
        }
        out.pool_src_tex = room_overlay_handoff_.textureId();
        out.pool_src_w = n;
        out.pool_src_h = n * n;
    }
    else
    {
        out.atlas_rgba = std::move(rgba);
    }
    return true;
}

bool GameWrapperCaptureEffect3D::IsPointOnActiveSurface(float, float, float, const GridContext3D&) const
{
    return true;
}
