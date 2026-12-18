// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GAMEWRAPPERCAPTURE_H
#define GAMEWRAPPERCAPTURE_H

#include "Game/GameLightingBridge.h"
#include "Game/GameLightingFormat.h"
#include "RGBController.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct GridContext3D;

struct ControllerTransform;

namespace GameWrapperCapture
{

/** Spatial-band destinations for one game channel (bit N = enum value N).
 *  Peripheral type bits (Keyboard…RoomLights) remain for legacy JSON migrate only. */
enum class TargetDevice : int
{
    Off = 0, /**< sentinel — not stored as a bit */
    Keyboard = 1,   /**< legacy type destination */
    Mouse = 2,
    Mousepad = 3,
    Headset = 4,
    Keypad = 5,
    RoomLights = 6, /**< legacy: any OpenRGB controller */
    WholeRoom = 7,
    Desk = 8,
    Floor = 9,
    Ceiling = 10,
    Left = 11,
    Right = 12,
};

using TargetMask = std::uint32_t;

inline constexpr TargetMask TargetBit(TargetDevice t)
{
    if(t == TargetDevice::Off)
    {
        return 0u;
    }
    return 1u << static_cast<unsigned>(t);
}

/** Type-style destinations from older profiles (migrated to controller keys). */
inline constexpr TargetMask kLegacyTypeDestinationBits =
    TargetBit(TargetDevice::Keyboard) | TargetBit(TargetDevice::Mouse) | TargetBit(TargetDevice::Mousepad) |
    TargetBit(TargetDevice::Headset) | TargetBit(TargetDevice::Keypad) | TargetBit(TargetDevice::RoomLights);

inline constexpr TargetMask kSpatialDestinationBits =
    TargetBit(TargetDevice::WholeRoom) | TargetBit(TargetDevice::Desk) | TargetBit(TargetDevice::Floor) |
    TargetBit(TargetDevice::Ceiling) | TargetBit(TargetDevice::Left) | TargetBit(TargetDevice::Right);

struct DeviceMapping
{
    bool enabled = true;
    /** Spatial bands; may briefly hold legacy type bits until MigrateLegacyTypeTargets. */
    TargetMask targets = 0;
    /** Placed scene controllers (AmbxPinKey) that play this channel. */
    std::vector<std::string> controllers;

    bool HasTarget(TargetDevice t) const
    {
        return (targets & TargetBit(t)) != 0;
    }

    void SetTarget(TargetDevice t, bool on)
    {
        if(t == TargetDevice::Off)
        {
            if(!on)
            {
                targets = 0;
            }
            return;
        }
        if(on)
        {
            targets |= TargetBit(t);
        }
        else
        {
            targets &= ~TargetBit(t);
        }
    }

    void ClearTargets()
    {
        targets = 0;
    }

    void ClearControllers()
    {
        controllers.clear();
    }

    void ClearDestinations()
    {
        ClearTargets();
        ClearControllers();
    }

    bool HasController(const std::string& key) const
    {
        if(key.empty())
        {
            return false;
        }
        for(const std::string& k : controllers)
        {
            if(k == key)
            {
                return true;
            }
        }
        return false;
    }

    void SetController(const std::string& key, bool on)
    {
        if(key.empty())
        {
            return;
        }
        const auto it = std::find(controllers.begin(), controllers.end(), key);
        if(on)
        {
            if(it == controllers.end())
            {
                controllers.push_back(key);
            }
        }
        else if(it != controllers.end())
        {
            controllers.erase(it);
        }
    }

    bool HasAnySpatialTarget() const
    {
        return (targets & kSpatialDestinationBits) != 0;
    }

    bool HasAnyLegacyTypeTarget() const
    {
        return (targets & kLegacyTypeDestinationBits) != 0;
    }

    /** Controllers and/or spatial bands (legacy type bits count until migrated). Empty = silent. */
    bool HasAnyDestination() const
    {
        return !controllers.empty() || HasAnySpatialTarget() || HasAnyLegacyTypeTarget();
    }

    std::vector<TargetDevice> ListedSpatialTargets() const
    {
        std::vector<TargetDevice> out;
        for(int i = static_cast<int>(TargetDevice::WholeRoom); i <= static_cast<int>(TargetDevice::Right); ++i)
        {
            const auto t = static_cast<TargetDevice>(i);
            if(HasTarget(t))
            {
                out.push_back(t);
            }
        }
        return out;
    }
};

using DeviceMapArray = std::array<DeviceMapping, GameLightingFormat::kDeviceCount>;

/** Per-device amBX pin: Auto by position, or lock to a compass cell. */
struct AmbxPin
{
    int zone = -1;        /**< -1 Auto, else 0..8 (NW N NE W C E SW S SE) */
    bool enabled = true;
    int brightness = 100; /**< 0..100 */

    bool IsDefault() const { return zone < 0 && enabled && brightness >= 100; }
};

struct Settings
{
    bool max_blend = true; /**< overlapping destinations keep the brighter colour */
    DeviceMapArray devices{};
    std::string active_game; /**< shim source basename */
    std::map<std::string, DeviceMapArray> game_profiles;
    /**
     * Per-game preferred lighting system when multiple shims can feed.
     * Key: PreferredGameKey(source). Value: auto|chroma|ambx|logitech|lightfx|icue|gamesense|msi.
     */
    std::map<std::string, std::string> preferred_system;
    /** Keyed by AmbxPinKey(controller). Only non-default pins are kept. */
    std::map<std::string, AmbxPin> ambx_pins;

    Settings()
    {
        ApplyIdentityMap(devices);
    }

    /** Enable all channels; clear destinations (BindIdentityControllers fills keys from the scene). */
    static void ApplyIdentityMap(DeviceMapArray& out)
    {
        for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
        {
            out[i] = DeviceMapping{};
            out[i].enabled = true;
        }
    }
};

/** Controller pin key (name@location[#zone:led]). Empty for nullptr. */
std::string AmbxPinKey(const ControllerTransform* ctrl);

bool SpatialTargetApplies(TargetDevice target, float x01, float y01);

/** OpenRGB type matches a GW01 channel for identity / legacy migrate. */
bool DeviceTypeMatchesChannel(device_type type, GameLightingFormat::DeviceId channel);

/**
 * Default map: enable Keyboard / Mouse / Headset and bind placed controllers of
 * matching OpenRGB type. Mousepad / Keypad / ChromaLink stay off with no destinations
 * (ChromaLink is 5 virtual LEDs for 3rd-party strips — user opts in and assigns).
 */
void BindIdentityControllers(DeviceMapArray& out);

/** Expand legacy type bits into controller keys (skip channels that already list controllers). */
void MigrateLegacyTypeTargets(DeviceMapArray& out);

std::string NormalizeGameKey(const std::string& source);

/** Bare game id for preferred_system (strip vendor prefix + .exe, lower). */
std::string PreferredGameKey(const std::string& source);

bool IsAmbxSource(const std::string& source);
bool IsLightFxSource(const std::string& source);
bool IsLogitechSource(const std::string& source);
bool IsIcueSource(const std::string& source);
bool IsGameSenseSource(const std::string& source);
bool IsMsiSource(const std::string& source);
const char* VendorSystemLabel(const std::string& source);

/** Wire / picker id: auto|chroma|ambx|logitech|lightfx|icue|gamesense|msi. */
std::string PreferredSystemIdFromSource(const std::string& source);
std::string NormalizePreferredSystemId(const std::string& id);
bool IsKnownPreferredSystemId(const std::string& id);
/** Publish settings.preferred_system into GameLightingBridge arbitration. */
void PublishPreferredSystems(const Settings& settings);
std::string PreferredSystemForGame(const Settings& settings, const std::string& source_or_key);

enum class FeedMode : int
{
    Hub = 0,
    Ambx = 1,
    Logitech = 2,
    Razer = 3,
    LightFx = 4,   /**< Alienware wash → shared Wash/Cue/Event destination map */
    Icue = 5,      /**< CgSDK cues → same map */
    GameSense = 6, /**< CS2 GSI events → same map */
    Msi = 7,       /**< MSI Ambient Link → wash map (shim TBD) */
};

FeedMode DetectFeedMode(const std::string& source);
bool IsAmbxCubeGrid(const GameLightingBridge::DeviceSample& sample);

/** LightFX / iCUE / GameSense / MSI — one UI + Keyboard-slot destination map (not amBX cube). */
bool IsSemanticWashMode(FeedMode mode);

/** Per-vendor strings for the shared wash page (channel title, tips, Template label). */
struct SemanticWashCopy
{
    const char* channel_title;       /**< "Wash" / "Cue" / "Event" */
    const char* live_subtitle;       /**< Under the live card title */
    const char* swatch_tip;
    const char* waiting;             /**< Idle status line */
    const char* waiting_tip;
    const char* mode_hint;           /**< Status card strip */
    const char* template_whole_room; /**< e.g. "Wash → whole room" */
    const char* enable_a11y;
    const char* enable_tip;
    const char* channel_subtitle;
};
const SemanticWashCopy& SemanticWashCopyFor(FeedMode mode);

void SyncActiveGameProfile(Settings& settings,
                           const std::string& live_source,
                           const GameLightingBridge::LightingSnapshot* snap_for_new = nullptr);

void ApplySeenChannelsDefault(DeviceMapArray& out, const GameLightingBridge::LightingSnapshot& snap);

/** Reset map to identity (bind placed controllers by type). */
void ApplyPresetDefault(Settings& s);
/** Keyboard channel → whole room; other channels off / cleared. */
void ApplyPresetKeyboardWholeRoom(Settings& s);
/** Every channel → whole room. */
void ApplyPresetAllWholeRoom(Settings& s);

RGBColor RenderColor(const GameLightingBridge::LightingSnapshot& snap,
                     float grid_x,
                     float grid_y,
                     float grid_z,
                     float origin_x,
                     float origin_y,
                     float origin_z,
                     const GridContext3D& grid,
                     const Settings& settings,
                     float time_sec = 0.f);

} // namespace GameWrapperCapture

#endif
