// SPDX-License-Identifier: GPL-2.0-only

#ifndef GAMEWRAPPERCAPTURE_H
#define GAMEWRAPPERCAPTURE_H

#include "Game/GameLightingBridge.h"
#include "Game/GameLightingFormat.h"
#include "RGBController.h"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct GridContext3D;

struct ControllerTransform;

namespace GameWrapperCapture
{

/** Multi-select destinations for one Chroma channel (bit N = enum value N). */
enum class TargetDevice : int
{
    Off = 0, /**< sentinel — not stored as a bit */
    Keyboard = 1,
    Mouse = 2,
    Mousepad = 3,
    Headset = 4,
    Keypad = 5,
    RoomLights = 6, /**< any OpenRGB controller */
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

inline constexpr TargetMask kAllDestinationBits =
    TargetBit(TargetDevice::Keyboard) | TargetBit(TargetDevice::Mouse) | TargetBit(TargetDevice::Mousepad) |
    TargetBit(TargetDevice::Headset) | TargetBit(TargetDevice::Keypad) | TargetBit(TargetDevice::RoomLights) |
    TargetBit(TargetDevice::WholeRoom) | TargetBit(TargetDevice::Desk) | TargetBit(TargetDevice::Floor) |
    TargetBit(TargetDevice::Ceiling) | TargetBit(TargetDevice::Left) | TargetBit(TargetDevice::Right);

struct DeviceMapping
{
    bool enabled = true;
    TargetMask targets = 0;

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

    bool HasAnyTarget() const
    {
        return (targets & kAllDestinationBits) != 0;
    }

    std::vector<TargetDevice> ListedTargets() const
    {
        std::vector<TargetDevice> out;
        for(int i = 1; i <= static_cast<int>(TargetDevice::Right); ++i)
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

/** amBX-style per-device pin: Philips placed each light by zone; we place by
 *  position (radar) and let the user pin a device to one zone instead. */
struct AmbxPin
{
    int zone = -1;        /**< -1 Auto (by position), else compass cell 0..8 (NW N NE W C E SW S SE) */
    bool enabled = true;  /**< false: the device stays out of amBX games */
    int brightness = 100; /**< percent, 0..100 */

    bool IsDefault() const { return zone < 0 && enabled && brightness >= 100; }
};

struct Settings
{
    bool max_blend = true; /**< overlapping destinations keep the brighter colour */
    DeviceMapArray devices{};
    std::string active_game; /**< shim source basename */
    std::map<std::string, DeviceMapArray> game_profiles;
    /** Keyed by AmbxPinKey(controller). Only non-default pins are kept. */
    std::map<std::string, AmbxPin> ambx_pins;

    Settings()
    {
        ApplyIdentityMap(devices);
    }

    static void ApplyIdentityMap(DeviceMapArray& out)
    {
        /* Each Chroma channel → matching OpenRGB controller (not whole room). */
        for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
        {
            out[i] = DeviceMapping{};
            out[i].enabled = true;
        }
        out[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)].targets =
            TargetBit(TargetDevice::Keyboard);
        out[static_cast<size_t>(GameLightingFormat::DeviceId::Mouse)].targets =
            TargetBit(TargetDevice::Mouse);
        out[static_cast<size_t>(GameLightingFormat::DeviceId::Mousepad)].targets =
            TargetBit(TargetDevice::Mousepad);
        out[static_cast<size_t>(GameLightingFormat::DeviceId::Headset)].targets =
            TargetBit(TargetDevice::Headset);
        out[static_cast<size_t>(GameLightingFormat::DeviceId::Keypad)].targets =
            TargetBit(TargetDevice::Keypad);
        out[static_cast<size_t>(GameLightingFormat::DeviceId::ChromaLink)].targets =
            TargetBit(TargetDevice::RoomLights);
    }
};

/** Stable key for a placed controller: name @ location, plus zone/LED item when
 *  the transform is one zone or LED of a device. Empty for nullptr. */
std::string AmbxPinKey(const ControllerTransform* ctrl);

bool IsPeripheralTarget(TargetDevice target);
bool IsSpatialTarget(TargetDevice target);
bool ControllerMatchesTarget(device_type type, TargetDevice target);
bool SpatialTargetApplies(TargetDevice target, float x01, float y01);

std::string NormalizeGameKey(const std::string& source);

/** True when the shim source is an amBX lane (`amBX`, `amBX.update`, `ambx_play`, …). */
bool IsAmbxSource(const std::string& source);

/** True when the shim source is LightFX (`lfx:…`). */
bool IsLightFxSource(const std::string& source);

/** True when the shim source is Logitech Lightsync (`logi:…`). */
bool IsLogitechSource(const std::string& source);

/** Banner / status label for a GW01 source (amBX / Lightsync / LightFX / Chroma). */
const char* VendorSystemLabel(const std::string& source);

/** Philips / LightFX 3×3×3 cube on the wire: 9×3 Keyboard DeviceGrid. */
bool IsAmbxCubeGrid(const GameLightingBridge::DeviceSample& sample);

/** Live spatial-cube feed: amBX / LightFX source and/or a 9×3 Keyboard grid. */
bool IsAmbxLive(const GameLightingBridge::LightingSnapshot& snap);

void SyncActiveGameProfile(Settings& settings,
                           const std::string& live_source,
                           const GameLightingBridge::LightingSnapshot* snap_for_new = nullptr);

void ApplySeenChannelsDefault(DeviceMapArray& out, const GameLightingBridge::LightingSnapshot& snap);

void ApplyPresetDefault(Settings& s);
void ApplyPresetPeripheralIdentity(Settings& s);
void ApplyPresetKeyboardWholeRoom(Settings& s);
void ApplyPresetAllWholeRoom(Settings& s);
/** Keyboard (amBX cube) → whole room; other Chroma slots off. */
void ApplyPresetAmbxCube(Settings& s);

RGBColor RenderColor(const GameLightingBridge::LightingSnapshot& snap,
                     float grid_x,
                     float grid_y,
                     float grid_z,
                     float origin_x,
                     float origin_y,
                     float origin_z,
                     const GridContext3D& grid,
                     const Settings& settings);

} // namespace GameWrapperCapture

#endif
