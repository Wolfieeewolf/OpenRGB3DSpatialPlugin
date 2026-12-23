// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCapture.h"
#include "CgCueMap.h"
#include "ControllerLayout3D.h"
#include "DeviceLedSender.h"
#include "Geometry3DUtils.h"
#include "GpuRoomGridOverlay.h"
#include "LEDPosition3D.h"
#include "VirtualController3D.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cctype>
#include <memory>
#include <utility>
#include <vector>

namespace GameWrapperCapture
{

bool IsAmbxCubeGrid(const GameLightingBridge::DeviceSample& sample)
{
    return sample.has_grid && sample.grid_rows == 9 && sample.grid_cols == 3;
}

static bool SourceStartsWithCi(const std::string& source, const char* prefix, std::size_t n)
{
    const std::string key = NormalizeGameKey(source);
    if(key.size() < n)
    {
        return false;
    }
    for(std::size_t i = 0; i < n; ++i)
    {
        if(std::tolower(static_cast<unsigned char>(key[i])) !=
           static_cast<unsigned char>(prefix[i]))
        {
            return false;
        }
    }
    return true;
}

static bool IsAmbxSource(const std::string& source)
{
    return SourceStartsWithCi(source, "ambx", 4);
}

static bool IsLightFxSource(const std::string& source)
{
    return SourceStartsWithCi(source, "lfx:", 4);
}

static bool IsLogitechSource(const std::string& source)
{
    return SourceStartsWithCi(source, "logi:", 5);
}

static bool IsIcueSource(const std::string& source)
{
    return SourceStartsWithCi(source, "cg:", 3);
}

static bool IsMsiSource(const std::string& source)
{
    return SourceStartsWithCi(source, "msi:", 4);
}

const char* VendorSystemLabel(const std::string& source)
{
    if(source.empty())
    {
        return "";
    }
    if(IsAmbxSource(source))
    {
        return "amBX";
    }
    if(IsLogitechSource(source))
    {
        return "Logitech Lightsync";
    }
    if(IsLightFxSource(source))
    {
        return "LightFX";
    }
    if(IsIcueSource(source))
    {
        return "iCUE";
    }
    if(IsMsiSource(source))
    {
        return "MSI Ambient Link";
    }
    return "Razer Chroma";
}

std::string PreferredGameKey(const std::string& source)
{
    std::string s = NormalizeGameKey(source);
    if(s.empty())
    {
        return {};
    }
    for(char& c : s)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    const std::string::size_type colon = s.find(':');
    if(colon != std::string::npos)
    {
        s.erase(0, colon + 1);
    }
    if(s.size() > 4 && s.compare(s.size() - 4, 4, ".exe") == 0)
    {
        s.erase(s.size() - 4);
    }
    /* Drop hash-truncation suffix from long GW01 names (…#abcd). */
    const std::string::size_type hash = s.rfind('#');
    if(hash != std::string::npos && s.size() - hash == 5)
    {
        s.erase(hash);
    }
    return s;
}

static bool IsKnownPreferredSystemId(const std::string& id)
{
    return id == "auto" || id == "chroma" || id == "ambx" || id == "logitech" || id == "lightfx" ||
           id == "icue" || id == "msi";
}

std::string NormalizePreferredSystemId(const std::string& id)
{
    std::string s = id;
    for(char& c : s)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if(IsKnownPreferredSystemId(s))
        return s;
    return "auto";
}

void PublishPreferredSystems(const Settings& settings)
{
    GameLightingBridge::SetPreferredSystems(settings.preferred_system);
}

std::string PreferredSystemForGame(const Settings& settings, const std::string& source_or_key)
{
    const std::string key = PreferredGameKey(source_or_key);
    if(key.empty())
    {
        return "auto";
    }
    const std::map<std::string, std::string>::const_iterator it = settings.preferred_system.find(key);
    if(it == settings.preferred_system.end())
    {
        return "auto";
    }
    return NormalizePreferredSystemId(it->second);
}

FeedMode DetectFeedMode(const std::string& source)
{
    if(source.empty())
    {
        return FeedMode::Hub;
    }
    if(IsAmbxSource(source))
    {
        return FeedMode::Ambx;
    }
    if(IsLogitechSource(source))
    {
        return FeedMode::Logitech;
    }
    if(IsLightFxSource(source))
    {
        return FeedMode::LightFx;
    }
    if(IsIcueSource(source))
    {
        return FeedMode::Icue;
    }
    if(IsMsiSource(source))
    {
        return FeedMode::Msi;
    }
    return FeedMode::Razer;
}

bool IsSemanticWashMode(FeedMode mode)
{
    return mode == FeedMode::Icue || mode == FeedMode::Msi;
}

bool IsCubeMode(FeedMode mode)
{
    return mode == FeedMode::Ambx || mode == FeedMode::LightFx;
}

bool ChannelSentBy(FeedMode mode, GameLightingFormat::DeviceId channel)
{
    using Id = GameLightingFormat::DeviceId;
    if(IsSemanticWashMode(mode))
        return channel == Id::Keyboard;
    switch(mode)
    {
        case FeedMode::Razer:
            return channel != Id::Speaker;
        case FeedMode::Logitech:
            return channel != Id::ChromaLink;
        case FeedMode::Ambx:
        case FeedMode::LightFx:
            return channel == Id::Keyboard;
        default:
            return true;
    }
}

const char* ChannelTitleFor(FeedMode mode, GameLightingFormat::DeviceId channel)
{
    if(mode == FeedMode::Logitech && channel == GameLightingFormat::DeviceId::Keypad)
        return "G-keys and logo";
    if(channel == GameLightingFormat::DeviceId::ChromaLink)
        return "Chroma Link";
    return GameLightingFormat::DeviceName(channel);
}

const SemanticWashCopy& SemanticWashCopyFor(FeedMode mode)
{
    /* Shown to the user: plain words, no SDK names. */
    static const SemanticWashCopy kIcue{
        "Game moment",
        "What is happening in the game, as a colour",
        "The look for what is happening right now",
        "Nothing yet",
        "What is happening in the game shows here while it plays.",
        "Game moments on every light",
        "Show the game's moments",
        "Show a look for what is happening in the game. Choose which lights show it below.",
        "Choose lights",
    };
    static const SemanticWashCopy kMsi{
        "Colour",
        "The one colour the game asks for",
        "What the game shows right now",
        "Nothing yet",
        "The game's colour shows here while it plays.",
        "Game colour on every light",
        "Show the game's colour",
        "Show the colour the game sends. Choose which lights show it below.",
        "Choose lights",
    };
    if(mode == FeedMode::Icue)
    {
        return kIcue;
    }
    return kMsi;
}

std::string AmbxPinKey(const ControllerTransform* ctrl)
{
    if(!ctrl)
    {
        return {};
    }
    if(ctrl->virtual_controller)
    {
        return "custom:" + ctrl->virtual_controller->GetName();
    }
    if(!ctrl->controller)
    {
        return {};
    }
    std::string key = ctrl->controller->GetName() + "@" + ctrl->controller->GetLocation();
    if(ctrl->granularity != 0 && ctrl->item_idx >= 0)
    {
        key += "#" + std::to_string(ctrl->granularity) + ":" + std::to_string(ctrl->item_idx);
    }
    return key;
}

static bool DeviceTypeMatchesChannel(device_type type, GameLightingFormat::DeviceId channel)
{
    switch(channel)
    {
        case GameLightingFormat::DeviceId::Keyboard:
            return type == DEVICE_TYPE_KEYBOARD || type == DEVICE_TYPE_LAPTOP;
        case GameLightingFormat::DeviceId::Mouse:
            return type == DEVICE_TYPE_MOUSE;
        case GameLightingFormat::DeviceId::Mousepad:
            return type == DEVICE_TYPE_MOUSEMAT;
        case GameLightingFormat::DeviceId::Headset:
            return type == DEVICE_TYPE_HEADSET || type == DEVICE_TYPE_HEADSET_STAND;
        case GameLightingFormat::DeviceId::Keypad:
            return type == DEVICE_TYPE_KEYPAD;
        case GameLightingFormat::DeviceId::Speaker:
            return type == DEVICE_TYPE_SPEAKER;
        default:
            return false;
    }
}

static bool HasOwnChannel(device_type type)
{
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        if(DeviceTypeMatchesChannel(type, static_cast<GameLightingFormat::DeviceId>(i)))
        {
            return true;
        }
    }
    return false;
}

/** The type OpenRGB gives the devices a custom controller is made of. When they differ, or are
 *  parts such as LED strips, the category saved with it decides. That is only second because it
 *  is coarser: keypads are filed under keyboards, mouse mats under mice. */
static device_type CustomControllerType(const VirtualController3D& custom)
{
    device_type type = DEVICE_TYPE_UNKNOWN;
    const RGBControllerInterface* last = nullptr;
    for(const GridLEDMapping& mapping : custom.GetMappings())
    {
        if(!mapping.controller || mapping.controller == last)
        {
            continue;
        }
        const device_type next = mapping.controller->GetDeviceType();
        if(last && next != type)
        {
            type = DEVICE_TYPE_UNKNOWN;
            break;
        }
        last = mapping.controller;
        type = next;
    }
    if(HasOwnChannel(type))
    {
        return type;
    }
    const std::string category = VirtualController3D::PresetCategoryFolder(custom.GetCategory());
    if(category == "keyboards")
    {
        return DEVICE_TYPE_KEYBOARD;
    }
    if(category == "mice")
    {
        return DEVICE_TYPE_MOUSE;
    }
    if(category == "headsets")
    {
        return DEVICE_TYPE_HEADSET;
    }
    if(category == "speakers")
    {
        return DEVICE_TYPE_SPEAKER;
    }
    return type;
}

static device_type PlacedLightType(const ControllerTransform& light)
{
    if(light.virtual_controller)
    {
        return CustomControllerType(*light.virtual_controller);
    }
    return light.controller ? light.controller->GetDeviceType() : DEVICE_TYPE_UNKNOWN;
}

static void SaveActiveGameMap(Settings& s)
{
    if(!s.active_game.empty())
    {
        s.game_profiles[s.active_game] = s.devices;
    }
}

void FillDefaultLights(Settings& settings)
{
    const std::vector<std::unique_ptr<ControllerTransform>>* list =
        SpatialLightingSceneProvider::instance()->controllers();
    if(!list || DeviceLedSender::IsPaused()) /* paused: OpenRGB may be freeing the devices */
    {
        return;
    }

    std::array<std::vector<std::string>, GameLightingFormat::kDeviceCount> matches;
    const bool one_colour = IsSemanticWashMode(DetectFeedMode(settings.active_game));
    for(const std::unique_ptr<ControllerTransform>& light : *list)
    {
        if(!light || light->hidden_by_virtual)
        {
            continue;
        }
        const device_type type = PlacedLightType(*light);
        for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
        {
            if(DeviceTypeMatchesChannel(type, static_cast<GameLightingFormat::DeviceId>(i)))
            {
                const std::size_t slot = one_colour ? static_cast<std::size_t>(GameLightingFormat::DeviceId::Keyboard) : i;
                matches[slot].push_back(AmbxPinKey(light.get()));
            }
        }
    }

    bool changed = false;
    for(std::size_t i = 0; i < matches.size(); ++i)
    {
        DeviceMapping& mapping = settings.devices[i];
        const bool on = !matches[i].empty();
        if(mapping.chosen || (mapping.enabled == on && mapping.controllers == matches[i]))
        {
            continue;
        }
        mapping.ClearDestinations();
        mapping.controllers = std::move(matches[i]);
        mapping.enabled = on;
        changed = true;
    }
    if(changed)
    {
        ++settings.map_changes;
        SaveActiveGameMap(settings);
    }
}

std::string NormalizeGameKey(const std::string& source)
{
    if(source.empty())
    {
        return {};
    }
    std::string s = source;
    const std::string::size_type slash = s.find_last_of("/\\");
    if(slash != std::string::npos)
    {
        s = s.substr(slash + 1);
    }
    while(!s.empty() && (s.back() == '\0' || std::isspace((unsigned char)s.back())))
    {
        s.pop_back();
    }
    return s;
}

void SyncActiveGameProfile(Settings& settings, const std::string& live_source)
{
    const std::string key = NormalizeGameKey(live_source);
    if(key.empty())
    {
        return;
    }

    if(settings.active_game != key)
    {
        SaveActiveGameMap(settings);
        settings.active_game = key;
        ++settings.map_changes;
        const std::map<std::string, DeviceMapArray>::iterator it = settings.game_profiles.find(key);
        settings.devices = it != settings.game_profiles.end() ? it->second : DeviceMapArray{};
    }
    FillDefaultLights(settings);
    SaveActiveGameMap(settings);
}

void ApplyPresetDefault(Settings& s)
{
    s.devices = DeviceMapArray{};
    FillDefaultLights(s);
    SaveActiveGameMap(s);
}

void ApplyPresetKeyboardWholeRoom(Settings& s)
{
    s.devices = DeviceMapArray{};
    for(DeviceMapping& mapping : s.devices)
    {
        mapping.chosen = true;
        mapping.enabled = false;
    }
    DeviceMapping& kb = s.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
    kb.enabled = true;
    kb.SetTarget(TargetDevice::WholeRoom, true);
    SaveActiveGameMap(s);
}

void ApplyPresetAllWholeRoom(Settings& s)
{
    s.devices = DeviceMapArray{};
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        s.devices[i].chosen = true;
        /* Chroma Link plays per link colour: its base colour (link 1) fills the room. */
        LightPick& pick = i == static_cast<std::uint8_t>(GameLightingFormat::DeviceId::ChromaLink)
                              ? s.devices[i].link_slots[0]
                              : s.devices[i];
        pick.SetTarget(TargetDevice::WholeRoom, true);
    }
    SaveActiveGameMap(s);
}

namespace
{

/** One colour source of the game's, in the order they win: a device channel, or one Chroma Link colour. */
struct Source
{
    const GameLightingBridge::DeviceSample* sample = nullptr;
    const LightPick* pick = nullptr;
    int link = -1; /* which of the Chroma Link colours */
    bool room = true; /* may fill the whole room */
};

/** Where a placed light's LEDs lie on it, in its own space. */
struct Extent
{
    Vector3D low{};
    Vector3D high{};
};

} // namespace

static bool HasPicture(const GameLightingBridge::DeviceSample& sample)
{
    return sample.has_grid && sample.grid_rows > 0 && sample.grid_cols > 0;
}

/** What shows now; the shader's list and the lights' own follow it. */
static std::vector<Source> SourcesOf(const GameLightingBridge::LightingSnapshot& snap, const Settings& settings)
{
    const FeedMode mode = DetectFeedMode(snap.source);
    const std::size_t kb = static_cast<std::size_t>(GameLightingFormat::DeviceId::Keyboard);
    const GameLightingBridge::DeviceSample& keyboard = snap.devices[kb];
    const DeviceMapping& keyboard_map = settings.devices[kb];
    std::vector<Source> sources;
    if(IsSemanticWashMode(mode))
    {
        const bool cue = mode == FeedMode::Icue && snap.semantic_cue.present;
        if((keyboard.active || cue) && keyboard_map.enabled && keyboard_map.HasAnyDestination())
        {
            sources.push_back({&keyboard, &keyboard_map});
        }
        return sources;
    }

    const bool cube = IsCubeMode(mode);
    const bool keyboard_fills_room = !cube && keyboard_map.enabled && keyboard_map.HasTarget(TargetDevice::WholeRoom)
        && keyboard.active && HasPicture(keyboard) && (int)keyboard.grid_rows * (int)keyboard.grid_cols > 1;
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        const GameLightingBridge::DeviceSample& sample = snap.devices[i];
        const DeviceMapping& map = settings.devices[i];
        if(!sample.active)
        {
            continue;
        }
        if(cube)
        {
            if(mode == FeedMode::LightFx || IsAmbxCubeGrid(sample))
            {
                sources.push_back({&sample, nullptr});
            }
            continue;
        }
        if(IsAmbxCubeGrid(sample) || !map.enabled || !map.HasAnyDestination())
        {
            continue;
        }
        if(i != static_cast<std::uint8_t>(GameLightingFormat::DeviceId::ChromaLink))
        {
            sources.push_back({&sample, &map});
            continue;
        }
        for(int k = 0; k < (int)kChromaLinkSlots; ++k)
        {
            sources.push_back({&sample, &map.link_slots[(std::size_t)k], k, !keyboard_fills_room});
        }
    }
    return sources;
}

static std::array<float, 3> CellColor(const GameLightingBridge::DeviceSample& sample, int row, int col)
{
    const unsigned char* const from = &sample.grid_rgb[((std::size_t)row * sample.grid_cols + (std::size_t)col) * 3u];
    return {from[0] / 255.0f, from[1] / 255.0f, from[2] / 255.0f};
}

/** The average of the lit cells in some columns; false when none is lit. */
static bool AverageOfLit(const GameLightingBridge::DeviceSample& sample, int first_col, int last_col,
                         std::array<float, 3>* average)
{
    std::array<float, 3> sum{};
    int lit = 0;
    for(int row = 0; row < (int)sample.grid_rows; ++row)
    {
        for(int col = first_col; col <= last_col; ++col)
        {
            const std::array<float, 3> cell = CellColor(sample, row, col);
            if(cell[0] + cell[1] + cell[2] < 0.02f)
            {
                continue;
            }
            for(std::size_t c = 0; c < 3; ++c)
            {
                sum[c] += cell[c];
            }
            ++lit;
        }
    }
    for(std::size_t c = 0; c < 3 && lit > 0; ++c)
    {
        (*average)[c] = sum[c] / (float)lit;
    }
    return lit > 0;
}

/** One colour for a part of the room: the middle of the picture, so a rainbow does not split it. */
static std::array<float, 3> RoomColor(const GameLightingBridge::DeviceSample& sample)
{
    std::array<float, 3> color = {sample.r, sample.g, sample.b};
    if(HasPicture(sample))
    {
        const int cols = (int)sample.grid_cols;
        const int first = cols / 3;
        if(!AverageOfLit(sample, first, std::min(cols - 1, std::max(first, 2 * cols / 3)), &color))
        {
            AverageOfLit(sample, 0, cols - 1, &color);
        }
    }
    return color;
}

static std::array<float, 3> LinkColor(const GameLightingBridge::DeviceSample& sample, int link)
{
    if(!HasPicture(sample))
    {
        return {sample.r, sample.g, sample.b};
    }
    const float along = ((float)link + 0.5f) / (float)kChromaLinkSlots;
    return CellColor(sample, (int)std::lround(0.5f * (float)(sample.grid_rows - 1)),
                     (int)std::lround(along * (float)(sample.grid_cols - 1)));
}

/* The numbers for game_wrapper.frag, in `own`:
     0  mode (kWash..kDevices there), sources, brightest wins (or the first), the spatial anchor's height 0..1
     1  a game moment's colour and strength
     2  where it shows, sweeping, how far the sweep is, the sparkle's clock (-1: no sparkle)
   then three for each source:
     first row of its picture, rows (0: no picture), columns, the parts of the room it plays on (kPart...)
     its colour when it has no picture
     its colour on those parts of the room */
void FillLayer(GpuRoomGridOverlayLayer& layer, const GameLightingBridge::LightingSnapshot& snap,
               const Settings& settings, const GridContext3D& grid, float time_sec)
{
    enum Part { kPartRoom = 1, kPartDesk = 2, kPartFloor = 4, kPartCeiling = 8, kPartLeft = 16, kPartRight = 32 };
    static const std::pair<TargetDevice, int> kParts[] = {
        {TargetDevice::WholeRoom, kPartRoom}, {TargetDevice::Desk, kPartDesk}, {TargetDevice::Floor, kPartFloor},
        {TargetDevice::Ceiling, kPartCeiling}, {TargetDevice::Left, kPartLeft}, {TargetDevice::Right, kPartRight}};
    constexpr int kFirst = 4;
    constexpr std::size_t kMost = (std::size_t)(GpuRoomGridOverlayLayer::kOwnSlots - kFirst) / 3u;
    static_assert(kMost >= GameLightingFormat::kDeviceCount - 1u + kChromaLinkSlots, "room for every source");

    const FeedMode mode = DetectFeedMode(snap.source);
    const std::vector<Source> sources = SourcesOf(snap, settings);
    CgCueMap::Look look;
    bool cue = false;
    if(mode == FeedMode::Icue && snap.semantic_cue.present)
    {
        const unsigned long long now_ms = (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        const float age_sec = snap.received_ms > 0 && now_ms >= snap.received_ms
            ? (float)(now_ms - snap.received_ms) / 1000.0f : 0.0f;
        cue = CgCueMap::Evaluate(snap, age_sec, time_sec, look);
    }

    layer.kind = GpuRoomGridOverlayLayer::KindGameWrapper;
    layer.place = GpuRoomGridOverlayLayer::PlaceRoom;
    layer.own[0][0] = cue ? 2.0f : IsSemanticWashMode(mode) ? 1.0f
        : mode == FeedMode::Ambx ? 3.0f : mode == FeedMode::LightFx ? 4.0f : 5.0f;
    layer.own[0][1] = (float)std::min(sources.size(), kMost);
    layer.own[0][2] = settings.max_blend ? 1.0f : 0.0f;
    layer.own[0][3] = GridAxisToUnitUnclamped(layer.origin[1], grid.min_y, grid.max_y);
    std::copy(look.rgb, look.rgb + 3, layer.own[1]);
    layer.own[1][3] = look.strength;
    layer.own[2][0] = (float)look.zone;
    layer.own[2][1] = look.sweeping ? 1.0f : 0.0f;
    layer.own[2][2] = look.sweep;
    layer.own[2][3] = look.sparkle_clock;

    /* The pictures go in one texture, below each other. */
    const bool pictures = !IsSemanticWashMode(mode);
    layer.tex_w = 1;
    layer.tex_h = 1;
    for(std::size_t i = 0; i < sources.size() && i < kMost && pictures; ++i)
    {
        if(sources[i].link < 0 && HasPicture(*sources[i].sample))
        {
            layer.tex_w = std::max(layer.tex_w, (int)sources[i].sample->grid_cols);
            layer.tex_h += (int)sources[i].sample->grid_rows;
        }
    }
    layer.atlas_rgba.assign((std::size_t)layer.tex_w * (std::size_t)layer.tex_h * 4u, 0);
    int row0 = 0;
    for(std::size_t i = 0; i < sources.size() && i < kMost; ++i)
    {
        const Source& source = sources[i];
        const GameLightingBridge::DeviceSample& sample = *source.sample;
        float (*const own)[4] = &layer.own[kFirst + (int)i * 3];
        std::array<float, 3> color = {sample.r, sample.g, sample.b};
        std::array<float, 3> room = color;
        if(source.link >= 0)
        {
            color = room = LinkColor(sample, source.link);
        }
        else if(pictures && HasPicture(sample) && (mode != FeedMode::LightFx || IsAmbxCubeGrid(sample)))
        {
            own[0][0] = (float)row0;
            own[0][1] = (float)sample.grid_rows;
            own[0][2] = (float)sample.grid_cols;
            for(int row = 0; row < (int)sample.grid_rows; ++row, ++row0)
            {
                const unsigned char* from = &sample.grid_rgb[(std::size_t)row * sample.grid_cols * 3u];
                unsigned char* to = &layer.atlas_rgba[(std::size_t)row0 * (std::size_t)layer.tex_w * 4u];
                for(int col = 0; col < (int)sample.grid_cols; ++col, from += 3, to += 4)
                {
                    std::copy(from, from + 3, to);
                    to[3] = 255;
                }
            }
            room = RoomColor(sample);
        }
        int parts = 0;
        for(const std::pair<TargetDevice, int>& part : kParts)
        {
            if(source.pick && source.pick->HasTarget(part.first) && (source.room || part.first != TargetDevice::WholeRoom))
            {
                parts |= part.second;
            }
        }
        own[0][3] = (float)parts;
        std::copy(color.begin(), color.end(), own[1]);
        std::copy(room.begin(), room.end(), own[2]);
    }
}

/** `device`'s LEDs only, or all of the light's when it is null or has none on it. */
static Extent ExtentOf(const ControllerTransform& light, const RGBControllerInterface* device)
{
    Extent e;
    bool found = false;
    for(const LEDPosition3D& led : light.led_positions)
    {
        if(!device || led.controller != device)
        {
            continue;
        }
        const Vector3D& p = led.local_position;
        e.low  = found ? Vector3D{std::min(e.low.x, p.x), std::min(e.low.y, p.y), std::min(e.low.z, p.z)} : p;
        e.high = found ? Vector3D{std::max(e.high.x, p.x), std::max(e.high.y, p.y), std::max(e.high.z, p.z)} : p;
        found = true;
    }
    if(!found)
    {
        ControllerLayout3D::CalculateControllerLocalBounds(&light, e.low, e.high);
    }
    return e;
}

static float Along(float at, float low, float high)
{
    return std::fabs(high - low) > 1e-6f ? std::clamp((at - low) / (high - low), 0.0f, 1.0f) : 0.5f;
}

std::vector<float> DescribeLights(const SpatialEffect3D::LightSet& set,
                                  const GameLightingBridge::LightingSnapshot& snap, const Settings& settings)
{
    const FeedMode mode = DetectFeedMode(snap.source);
    const std::vector<Source> sources = SourcesOf(snap, settings);
    std::vector<float> about(set.lights.size() * 4u, 0.0f);
    const ControllerTransform* device = nullptr;
    float same[4] = {}; /* for every LED on this device */
    Vector3D center{};
    std::map<const RGBControllerInterface*, Extent> extents; /* by the real device mapped in */
    for(std::size_t i = 0; i < set.lights.size(); ++i)
    {
        const SpatialEffect3D::LightSet::Light& light = set.lights[i];
        float* const out = &about[i * 4u];
        if(i == 0 || light.device != device)
        {
            device = light.device;
            const std::string key = AmbxPinKey(device);
            extents.clear();
            same[0] = same[1] = 0.5f;
            if(IsCubeMode(mode))
            {
                const std::map<std::string, AmbxPin>::const_iterator pin = settings.ambx_pins.find(key);
                const bool pinned = pin != settings.ambx_pins.end();
                same[2] = !pinned ? -1.0f : (float)(mode == FeedMode::LightFx ? pin->second.lightfx : pin->second.zone);
                same[3] = !pinned ? 1.0f : !pin->second.enabled ? 0.0f
                    : (float)std::clamp(pin->second.brightness, 0, 100) / 100.0f;
            }
            else
            {
                int chosen = 0;
                for(std::size_t s = 0; s < sources.size(); ++s)
                {
                    chosen |= sources[s].pick->HasController(key) ? 1 << s : 0;
                }
                same[2] = (float)chosen;
                same[3] = 0.0f;
                if(device)
                {
                    center = ControllerLayout3D::GetLedLocalCenter(device);
                }
            }
        }
        std::copy(same, same + 4, out);
        if(IsCubeMode(mode) || !device || same[2] < 0.5f || (std::size_t)light.index >= device->led_positions.size())
        {
            continue;
        }
        /* Where the LED is on the real device it belongs to: that is what the picture is of. */
        const RGBControllerInterface* const real =
            device->controller ? nullptr : device->led_positions[(std::size_t)light.index].controller;
        if(!device->controller && !real)
        {
            continue;
        }
        std::map<const RGBControllerInterface*, Extent>::iterator found = extents.find(real);
        if(found == extents.end())
        {
            found = extents.emplace(real, ExtentOf(*device, real)).first;
        }
        const Extent& e = found->second;
        const Vector3D world{set.points[i * 3u], set.points[i * 3u + 1u], set.points[i * 3u + 2u]};
        const Vector3D rel = Geometry3D::TransformWorldToLocalScaled(world, device->transform);
        const float height = e.high.y - e.low.y;
        const float depth = e.high.z - e.low.z;
        /* Row 0 (the Esc row) is at the smallest place on either axis: not flipped. */
        out[0] = Along(rel.x + center.x, e.low.x, e.high.x);
        out[1] = std::fabs(depth) >= std::fabs(height) ? Along(rel.z + center.z, e.low.z, e.high.z)
                                                       : Along(rel.y + center.y, e.low.y, e.high.y);
    }
    return about;
}

} // namespace GameWrapperCapture
