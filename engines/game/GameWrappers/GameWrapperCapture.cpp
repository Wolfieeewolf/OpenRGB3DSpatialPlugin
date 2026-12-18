// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameWrapperCapture.h"
#include "CgCueMap.h"
#include "ControllerLayout3D.h"
#include "Geometry3DUtils.h"
#include "LEDPosition3D.h"
#include "VirtualController3D.h"
#include "SpatialEffect3D.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"
#include "../Minecraft/MinecraftGame.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <memory>
#include <vector>

namespace GameWrapperCapture
{

static RGBColor MakeRgb(float r, float g, float b)
{
    return (RGBColor)(((unsigned)std::lround(std::clamp(b, 0.0f, 1.0f) * 255.0f) << 16) |
                      ((unsigned)std::lround(std::clamp(g, 0.0f, 1.0f) * 255.0f) << 8) |
                      (unsigned)std::lround(std::clamp(r, 0.0f, 1.0f) * 255.0f));
}

static RGBColor MaxRgb(RGBColor a, RGBColor b)
{
    const unsigned char ar = (unsigned char)(a & 0xFF);
    const unsigned char ag = (unsigned char)((a >> 8) & 0xFF);
    const unsigned char ab = (unsigned char)((a >> 16) & 0xFF);
    const unsigned char br = (unsigned char)(b & 0xFF);
    const unsigned char bg = (unsigned char)((b >> 8) & 0xFF);
    const unsigned char bb = (unsigned char)((b >> 16) & 0xFF);
    return MakeRgb(std::max(ar, br) / 255.0f, std::max(ag, bg) / 255.0f, std::max(ab, bb) / 255.0f);
}

static const ControllerTransform* CurrentShadingController()
{
    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    if(!provider)
    {
        return nullptr;
    }
    const int idx = provider->shadingControllerIndex();
    const std::vector<std::unique_ptr<ControllerTransform>>* transforms = provider->controllers();
    if(!transforms || idx < 0 || idx >= (int)transforms->size())
    {
        return nullptr;
    }
    return (*transforms)[(size_t)idx].get();
}

namespace
{

/** Per-LED render calls hit this every sample; bounds only change with the layout. */
struct LocalUvCache
{
    const ControllerTransform* ctrl = nullptr;
    const RGBControllerInterface* device = nullptr;
    std::size_t led_count = 0;
    unsigned int layout_revision = 0;
    Vector3D center{};
    Vector3D local_min{};
    Vector3D local_max{};
};

void ControllerLocalUv01(const ControllerTransform* ctrl,
                                const RGBControllerInterface* only_device,
                                float world_x,
                                float world_y,
                                float world_z,
                                float& out_u,
                                float& out_v)
{
    out_u = 0.5f;
    out_v = 0.5f;
    if(!ctrl || ctrl->led_positions.empty())
    {
        return;
    }

    /* UV spans the LED's own device inside a custom controller. */
    static thread_local LocalUvCache cache;
    const unsigned int rev = ControllerLayout3D::LayoutRevision();
    if(cache.ctrl != ctrl || cache.device != only_device || cache.led_count != ctrl->led_positions.size() ||
       cache.layout_revision != rev)
    {
        cache.ctrl = ctrl;
        cache.device = only_device;
        cache.led_count = ctrl->led_positions.size();
        cache.layout_revision = rev;
        cache.center = ControllerLayout3D::GetLedLocalCenter(ctrl);
        bool found = false;
        if(only_device)
        {
            for(const LEDPosition3D& led : ctrl->led_positions)
            {
                if(led.controller != only_device)
                    continue;
                const Vector3D& p = led.local_position;
                if(!found)
                {
                    cache.local_min = p;
                    cache.local_max = p;
                    found = true;
                    continue;
                }
                cache.local_min = {std::min(cache.local_min.x, p.x), std::min(cache.local_min.y, p.y), std::min(cache.local_min.z, p.z)};
                cache.local_max = {std::max(cache.local_max.x, p.x), std::max(cache.local_max.y, p.y), std::max(cache.local_max.z, p.z)};
            }
        }
        if(!found)
            ControllerLayout3D::CalculateControllerLocalBounds(ctrl, cache.local_min, cache.local_max);
    }
    const Vector3D local_min = cache.local_min;
    const Vector3D local_max = cache.local_max;
    const Vector3D center = cache.center;
    const Vector3D world{world_x, world_y, world_z};
    const Vector3D rel = Geometry3D::TransformWorldToLocalScaled(world, ctrl->transform);
    const Vector3D local{rel.x + center.x, rel.y + center.y, rel.z + center.z};

    const float sx = local_max.x - local_min.x;
    const float sy = local_max.y - local_min.y;
    const float sz = local_max.z - local_min.z;

    out_u = (std::fabs(sx) > 1e-6f) ? std::clamp((local.x - local_min.x) / sx, 0.0f, 1.0f) : 0.5f;
    if(std::fabs(sz) >= std::fabs(sy) && std::fabs(sz) > 1e-6f)
    {
        out_v = std::clamp((local.z - local_min.z) / sz, 0.0f, 1.0f);
    }
    else if(std::fabs(sy) > 1e-6f)
    {
        out_v = std::clamp((local.y - local_min.y) / sy, 0.0f, 1.0f);
    }
}

} // namespace

static void ReadGridCell(const GameLightingBridge::DeviceSample& sample,
                         int row,
                         int col,
                         float& out_r,
                         float& out_g,
                         float& out_b)
{
    const int rows = (int)sample.grid_rows;
    const int cols = (int)sample.grid_cols;
    row = std::clamp(row, 0, rows - 1);
    col = std::clamp(col, 0, cols - 1);
    const std::size_t off = ((std::size_t)row * (std::size_t)cols + (std::size_t)col) * 3u;
    out_r = sample.grid_rgb[off + 0] / 255.0f;
    out_g = sample.grid_rgb[off + 1] / 255.0f;
    out_b = sample.grid_rgb[off + 2] / 255.0f;
}

/** amBX seat radar: compass wedges + height bands from the Spatial Anchor. */
static void SampleAmbxRadar(const GameLightingBridge::DeviceSample& sample,
                            float grid_x,
                            float grid_y,
                            float grid_z,
                            float origin_x,
                            float origin_z,
                            const GridContext3D& grid,
                            float& out_r,
                            float& out_g,
                            float& out_b,
                            int pinned_cell = -1)
{
    /* Wedges clockwise from N → GW01 compass cell (NW0 N1 NE2 / W3 C4 E5 / SW6 S7 SE8). */
    static const int kSectorCell[8] = {1, 2, 5, 8, 7, 6, 3, 0};
    constexpr int kCellC = 4;
    constexpr float kEdgeBlend = 0.30f;  /* fraction of a wedge spent blending at each edge */
    constexpr float kCentreIn = 0.12f;   /* fully C inside this (0 = seat, 1 = wall) */
    constexpr float kCentreOut = 0.30f;  /* no C beyond this */

    const float left = std::max(1e-4f, origin_x - grid.min_x);
    const float right = std::max(1e-4f, grid.max_x - origin_x);
    const float front = std::max(1e-4f, origin_z - grid.min_z);
    const float back = std::max(1e-4f, grid.max_z - origin_z);
    const float dx = grid_x - origin_x;
    const float dz = grid_z - origin_z;
    const float east = dx <= 0.f ? dx / left : dx / right;     /* -1 west wall … +1 east wall */
    const float north = dz <= 0.f ? -dz / front : -dz / back;  /* +1 front wall … -1 back wall */
    const float radius = std::sqrt(east * east + north * north);

    /* Height band: absolute room height, 0 floor … 1 ceiling. Layer 0 = Top. */
    const float h = NormalizeGridAxis01(grid_y, grid.min_y, grid.max_y);
    auto smooth = [](float e0, float e1, float x) {
        const float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
        return t * t * (3.f - 2.f * t);
    };
    const float w_top = smooth(0.58f, 0.75f, h);
    const float w_bot = 1.f - smooth(0.25f, 0.42f, h);
    const float w_mid = std::max(0.f, 1.f - w_top - w_bot);
    auto cell_rgb = [&](int cell, float rgb[3]) {
        const int crow = cell / 3;
        const int ccol = cell % 3;
        const float w[3] = {w_top, w_mid, w_bot};
        rgb[0] = rgb[1] = rgb[2] = 0.f;
        for(int layer = 0; layer < 3; ++layer)
        {
            if(w[layer] <= 0.f)
                continue;
            float r, g, b;
            ReadGridCell(sample, layer * 3 + crow, ccol, r, g, b);
            rgb[0] += r * w[layer];
            rgb[1] += g * w[layer];
            rgb[2] += b * w[layer];
        }
    };

    if(pinned_cell >= 0 && pinned_cell < 9)
    {
        /* Pinned device: that one zone, still split by its height. */
        float rgb[3];
        cell_rgb(pinned_cell, rgb);
        out_r = std::clamp(rgb[0], 0.f, 1.f);
        out_g = std::clamp(rgb[1], 0.f, 1.f);
        out_b = std::clamp(rgb[2], 0.f, 1.f);
        return;
    }

    float dir[3] = {0.f, 0.f, 0.f};
    if(radius > 1e-4f)
    {
        float az = std::atan2(east, north); /* 0 = N, +π/2 = E */
        if(az < 0.f)
            az += 6.28318530718f;
        const float pos = az / 0.785398163397f; /* 0..8, wedge centres on integers */
        const int i0 = ((int)std::floor(pos)) & 7;
        const int i1 = (i0 + 1) & 7;
        const float t = pos - std::floor(pos);
        const float w1 = smooth(0.5f - kEdgeBlend * 0.5f, 0.5f + kEdgeBlend * 0.5f, t);
        float a[3], c[3];
        cell_rgb(kSectorCell[i0], a);
        cell_rgb(kSectorCell[i1], c);
        for(int k = 0; k < 3; ++k)
            dir[k] = a[k] + (c[k] - a[k]) * w1;
    }
    const float wc = 1.f - smooth(kCentreIn, kCentreOut, radius);
    float cen[3];
    cell_rgb(kCellC, cen);
    out_r = std::clamp(dir[0] + (cen[0] - dir[0]) * wc, 0.f, 1.f);
    out_g = std::clamp(dir[1] + (cen[1] - dir[1]) * wc, 0.f, 1.f);
    out_b = std::clamp(dir[2] + (cen[2] - dir[2]) * wc, 0.f, 1.f);
}

/** Room mood from keyboard center columns (avoid L/R rainbow splat). */
static void SampleChromaGridRoomMood(const GameLightingBridge::DeviceSample& sample,
                                     float /*x01*/,
                                     float& out_r,
                                     float& out_g,
                                     float& out_b)
{
    const int rows = (int)sample.grid_rows;
    const int cols = (int)sample.grid_cols;
    if(rows <= 0 || cols <= 0)
    {
        out_r = sample.r;
        out_g = sample.g;
        out_b = sample.b;
        return;
    }

    auto avg_cols = [&](int c0, int c1, float& ar, float& ag, float& ab) -> bool {
        double sr = 0, sg = 0, sb = 0;
        int n = 0;
        c0 = std::clamp(c0, 0, cols - 1);
        c1 = std::clamp(c1, 0, cols - 1);
        if(c1 < c0)
            std::swap(c0, c1);
        for(int row = 0; row < rows; ++row)
        {
            for(int col = c0; col <= c1; ++col)
            {
                float r, g, b;
                ReadGridCell(sample, row, col, r, g, b);
                if((r + g + b) < 0.02f)
                    continue;
                sr += r;
                sg += g;
                sb += b;
                ++n;
            }
        }
        if(n <= 0)
        {
            ar = ag = ab = 0.f;
            return false;
        }
        ar = (float)(sr / n);
        ag = (float)(sg / n);
        ab = (float)(sb / n);
        return true;
    };

    /* Center third of columns — follows spectrum/ambient without room splat. */
    const int c0 = cols / 3;
    const int c1 = std::max(c0, (2 * cols) / 3);
    if(avg_cols(c0, c1, out_r, out_g, out_b))
        return;
    if(avg_cols(0, cols - 1, out_r, out_g, out_b))
        return;
    out_r = sample.r;
    out_g = sample.g;
    out_b = sample.b;
}

/** UV sample for Logitech/Razer channel grids. amBX cubes use SampleAmbxRadar only. */
static void SampleDeviceColor(const GameLightingBridge::DeviceSample& sample,
                              float u01,
                              float v01,
                              float& out_r,
                              float& out_g,
                              float& out_b)
{
    if(!sample.has_grid || sample.grid_rows == 0 || sample.grid_cols == 0)
    {
        out_r = sample.r;
        out_g = sample.g;
        out_b = sample.b;
        return;
    }

    const int rows = (int)sample.grid_rows;
    const int cols = (int)sample.grid_cols;
    const float u = std::clamp(u01, 0.0f, 1.0f);
    const float v = std::clamp(v01, 0.0f, 1.0f);
    int col = (int)std::lround(u * (float)(cols - 1));
    int row = 0;
    if(rows > 1)
    {
        row = (int)std::lround((1.0f - v) * (float)(rows - 1));
    }
    col = std::clamp(col, 0, cols - 1);
    row = std::clamp(row, 0, rows - 1);
    ReadGridCell(sample, row, col, out_r, out_g, out_b);
}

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

bool IsAmbxSource(const std::string& source)
{
    return SourceStartsWithCi(source, "ambx", 4);
}

bool IsLightFxSource(const std::string& source)
{
    return SourceStartsWithCi(source, "lfx:", 4);
}

bool IsLogitechSource(const std::string& source)
{
    return SourceStartsWithCi(source, "logi:", 5);
}

bool IsIcueSource(const std::string& source)
{
    return SourceStartsWithCi(source, "cg:", 3);
}

bool IsGameSenseSource(const std::string& source)
{
    return SourceStartsWithCi(source, "gs:", 3);
}

bool IsMsiSource(const std::string& source)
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
    if(IsGameSenseSource(source))
    {
        return "GameSense";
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

std::string PreferredSystemIdFromSource(const std::string& source)
{
    if(source.empty())
    {
        return "auto";
    }
    if(IsAmbxSource(source))
    {
        return "ambx";
    }
    if(IsLogitechSource(source))
    {
        return "logitech";
    }
    if(IsLightFxSource(source))
    {
        return "lightfx";
    }
    if(IsIcueSource(source))
    {
        return "icue";
    }
    if(IsGameSenseSource(source))
    {
        return "gamesense";
    }
    if(IsMsiSource(source))
    {
        return "msi";
    }
    return "chroma";
}

std::string NormalizePreferredSystemId(const std::string& id)
{
    std::string s = id;
    for(char& c : s)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if(s.empty() || s == "auto" || s == "none" || s == "default")
    {
        return "auto";
    }
    if(s == "razer")
    {
        return "chroma";
    }
    if(s == "logi")
    {
        return "logitech";
    }
    if(s == "lfx")
    {
        return "lightfx";
    }
    if(s == "cg" || s == "cgsdk" || s == "corsair")
    {
        return "icue";
    }
    if(s == "gs" || s == "cs2")
    {
        return "gamesense";
    }
    if(s == "ambient" || s == "ambientlink" || s == "mystic")
    {
        return "msi";
    }
    if(IsKnownPreferredSystemId(s))
    {
        return s;
    }
    return "auto";
}

bool IsKnownPreferredSystemId(const std::string& id)
{
    return id == "auto" || id == "chroma" || id == "ambx" || id == "logitech" || id == "lightfx" ||
           id == "icue" || id == "gamesense" || id == "msi";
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
    const auto it = settings.preferred_system.find(key);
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
    if(IsGameSenseSource(source))
    {
        return FeedMode::GameSense;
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
    return mode == FeedMode::LightFx || mode == FeedMode::Icue || mode == FeedMode::GameSense ||
           mode == FeedMode::Msi;
}

const SemanticWashCopy& SemanticWashCopyFor(FeedMode mode)
{
    static const SemanticWashCopy kLightFx{
        "Wash",
        "LightFX wash colour; assign devices under Wash (destination map, not amBX radar)",
        "Live LightFX sample (map destinations below).",
        "Waiting for LightFX / iCUE / GameSense / MSI",
        "LightFX, CgSDK, CS2 GSI, or MSI Ambient Link → Wash/Cue/Event map (not amBX 9×3).",
        "LightFX: assign Wash destinations (controllers / room bands).",
        "Wash → whole room",
        "Enable LightFX wash channel",
        "Include the LightFX wash colour. Assign controllers or room bands below.",
        "Wash colour → controllers",
    };
    static const SemanticWashCopy kIcue{
        "Cue",
        "SemanticCue + CgCueMap animation → Cue destinations (not amBX 9×3)",
        "Winning cue look from CgCueMap (map destinations below).",
        "Waiting for LightFX / iCUE / GameSense / MSI",
        "LightFX, CgSDK, CS2 GSI, or MSI Ambient Link → Wash/Cue/Event map (not amBX 9×3).",
        "iCUE: CgCueMap palette/anim/zones → Cue destinations (controllers / room bands).",
        "Cue → whole room",
        "Enable iCUE cue channel",
        "Include the winning CgSDK cue look. Assign controllers or room bands below.",
        "Winning state/event → controllers",
    };
    static const SemanticWashCopy kGameSense{
        "Event",
        "GSI / GameSense event → colour; assign devices under Event",
        "Winning event colour (map destinations below).",
        "Waiting for LightFX / iCUE / GameSense / MSI",
        "LightFX, CgSDK, CS2 GSI, or MSI Ambient Link → Wash/Cue/Event map (not amBX 9×3).",
        "GameSense: assign Event destinations (controllers / room bands).",
        "Event → whole room",
        "Enable GameSense event channel",
        "Include the GSI event colour. Assign controllers or room bands below.",
        "Winning state/event → controllers",
    };
    static const SemanticWashCopy kMsi{
        "Wash",
        "MSI Ambient Link wash; assign devices under Wash (not amBX 9×3)",
        "Live MSI Ambient Link sample (map destinations below).",
        "Waiting for LightFX / iCUE / GameSense / MSI",
        "LightFX, CgSDK, CS2 GSI, or MSI Ambient Link → Wash/Cue/Event map (not amBX 9×3).",
        "MSI Ambient Link: assign Wash destinations (controllers / room bands).",
        "Wash → whole room",
        "Enable MSI wash channel",
        "Include the MSI Ambient Link colour. Assign controllers or room bands below.",
        "Ambient Link colour → controllers",
    };
    if(mode == FeedMode::GameSense)
    {
        return kGameSense;
    }
    if(mode == FeedMode::Icue)
    {
        return kIcue;
    }
    if(mode == FeedMode::Msi)
    {
        return kMsi;
    }
    return kLightFx;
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
    /* OpenRGB RGBController API: name + location identify a device instance. */
    std::string key = ctrl->controller->GetName() + "@" + ctrl->controller->GetLocation();
    if(ctrl->granularity != 0 && ctrl->item_idx >= 0)
    {
        key += "#" + std::to_string(ctrl->granularity) + ":" + std::to_string(ctrl->item_idx);
    }
    return key;
}

bool SpatialTargetApplies(TargetDevice target, float x01, float y01)
{
    switch(target)
    {
        case TargetDevice::WholeRoom:
            return true;
        case TargetDevice::Desk:
            return y01 >= 0.28f && y01 <= 0.72f;
        case TargetDevice::Floor:
            return y01 < 0.33f;
        case TargetDevice::Ceiling:
            return y01 > 0.66f;
        case TargetDevice::Left:
            return x01 < 0.45f;
        case TargetDevice::Right:
            return x01 > 0.55f;
        default:
            return false;
    }
}

bool DeviceTypeMatchesChannel(device_type type, GameLightingFormat::DeviceId channel)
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
        case GameLightingFormat::DeviceId::ChromaLink:
            /* Razer Chroma Link = 5 virtual LEDs for 3rd-party strips/cases/lights — not "any
             * non-keyboard" and not whole-room spatial. */
            return type == DEVICE_TYPE_LEDSTRIP || type == DEVICE_TYPE_CASE ||
                   type == DEVICE_TYPE_LIGHT || type == DEVICE_TYPE_ACCESSORY;
        default:
            return false;
    }
}

static bool IsDefaultIdentityChannel(GameLightingFormat::DeviceId channel)
{
    switch(channel)
    {
        case GameLightingFormat::DeviceId::Keyboard:
        case GameLightingFormat::DeviceId::Mouse:
        case GameLightingFormat::DeviceId::Headset:
            return true;
        default:
            return false;
    }
}

static device_type ControllerOpenRgbType(const ControllerTransform* ctrl)
{
    if(!ctrl || !ctrl->controller)
    {
        return DEVICE_TYPE_UNKNOWN;
    }
    return ctrl->controller->GetDeviceType();
}

void BindIdentityControllers(DeviceMapArray& out)
{
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        out[i].ClearDestinations();
        out[i].enabled =
            IsDefaultIdentityChannel(static_cast<GameLightingFormat::DeviceId>(i));
    }

    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    const std::vector<std::unique_ptr<ControllerTransform>>* list =
        provider ? provider->controllers() : nullptr;
    if(!list)
    {
        return;
    }

    for(std::size_t ti = 0; ti < list->size(); ++ti)
    {
        const ControllerTransform* ctrl = (*list)[ti].get();
        const std::string key = AmbxPinKey(ctrl);
        if(key.empty())
        {
            continue;
        }
        const device_type type = ControllerOpenRgbType(ctrl);
        for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
        {
            const auto channel = static_cast<GameLightingFormat::DeviceId>(i);
            if(!IsDefaultIdentityChannel(channel))
            {
                continue;
            }
            if(DeviceTypeMatchesChannel(type, channel))
            {
                out[i].SetController(key, true);
            }
        }
    }
}

void MigrateLegacyTypeTargets(DeviceMapArray& out)
{
    bool any_legacy = false;
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        if(out[i].HasAnyLegacyTypeTarget())
        {
            any_legacy = true;
            break;
        }
    }
    if(!any_legacy)
    {
        return;
    }

    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    const std::vector<std::unique_ptr<ControllerTransform>>* list =
        provider ? provider->controllers() : nullptr;
    /* Keep legacy type bits until the scene list exists so we can expand them. */
    if(!list || list->empty())
    {
        return;
    }

    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        DeviceMapping& map = out[i];
        if(!map.HasAnyLegacyTypeTarget())
        {
            continue;
        }

        /* New-format profiles already list controllers — only strip leftover type bits. */
        if(map.controllers.empty())
        {
            const auto channel = static_cast<GameLightingFormat::DeviceId>(i);
            const bool want_room_lights = map.HasTarget(TargetDevice::RoomLights);
            for(std::size_t ti = 0; ti < list->size(); ++ti)
            {
                const ControllerTransform* ctrl = (*list)[ti].get();
                const std::string key = AmbxPinKey(ctrl);
                if(key.empty())
                {
                    continue;
                }
                const device_type type = ControllerOpenRgbType(ctrl);
                bool match = false;
                if(want_room_lights)
                {
                    /* Legacy "Room lights" on ChromaLink → strip/case/light types only. */
                    match = (channel == GameLightingFormat::DeviceId::ChromaLink)
                                ? DeviceTypeMatchesChannel(type, channel)
                                : true;
                }
                if(!match && map.HasTarget(TargetDevice::Keyboard) &&
                   DeviceTypeMatchesChannel(type, GameLightingFormat::DeviceId::Keyboard))
                {
                    match = true;
                }
                if(!match && map.HasTarget(TargetDevice::Mouse) &&
                   DeviceTypeMatchesChannel(type, GameLightingFormat::DeviceId::Mouse))
                {
                    match = true;
                }
                if(!match && map.HasTarget(TargetDevice::Mousepad) &&
                   DeviceTypeMatchesChannel(type, GameLightingFormat::DeviceId::Mousepad))
                {
                    match = true;
                }
                if(!match && map.HasTarget(TargetDevice::Headset) &&
                   DeviceTypeMatchesChannel(type, GameLightingFormat::DeviceId::Headset))
                {
                    match = true;
                }
                if(!match && map.HasTarget(TargetDevice::Keypad) &&
                   DeviceTypeMatchesChannel(type, GameLightingFormat::DeviceId::Keypad))
                {
                    match = true;
                }
                if(match)
                {
                    map.SetController(key, true);
                }
            }
        }

        map.targets &= kSpatialDestinationBits;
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

void SyncActiveGameProfile(Settings& settings,
                           const std::string& live_source,
                           const GameLightingBridge::LightingSnapshot* snap_for_new)
{
    const std::string key = NormalizeGameKey(live_source);
    if(key.empty())
    {
        return;
    }

    if(settings.active_game == key)
    {
        settings.game_profiles[key] = settings.devices;
        return;
    }
    if(!settings.active_game.empty())
    {
        settings.game_profiles[settings.active_game] = settings.devices;
    }
    settings.active_game = key;
    const std::map<std::string, DeviceMapArray>::iterator it = settings.game_profiles.find(key);
    if(it != settings.game_profiles.end())
    {
        settings.devices = it->second;
    }
    else
    {
        if(snap_for_new)
        {
            ApplySeenChannelsDefault(settings.devices, *snap_for_new);
        }
        else
        {
            BindIdentityControllers(settings.devices);
        }
        settings.game_profiles[key] = settings.devices;
    }
}

void ApplySeenChannelsDefault(DeviceMapArray& out, const GameLightingBridge::LightingSnapshot& snap)
{
    /* Start from KB/Mouse/Headset identity; enable other peripherals only when the game
     * actually sends them. ChromaLink stays off until the user enables it and assigns
     * strip/case controllers (it must not fan out to the whole room). */
    BindIdentityControllers(out);
    if(!snap.has_devices)
        return;

    bool any_seen = false;
    SpatialLightingSceneProvider* provider = SpatialLightingSceneProvider::instance();
    const std::vector<std::unique_ptr<ControllerTransform>>* list =
        provider ? provider->controllers() : nullptr;

    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        const auto channel = static_cast<GameLightingFormat::DeviceId>(i);
        const bool seen = snap.devices[i].active;
        any_seen = any_seen || seen;

        if(channel == GameLightingFormat::DeviceId::ChromaLink)
        {
            out[i].enabled = false;
            out[i].ClearDestinations();
            continue;
        }

        if(IsDefaultIdentityChannel(channel))
        {
            /* Keep identity enable + binds; if the game never uses this slot, leave it on
             * so a quiet headset still mirrors when the title later paints it. */
            continue;
        }

        if(!seen)
        {
            out[i].enabled = false;
            out[i].ClearDestinations();
            continue;
        }

        out[i].enabled = true;
        out[i].ClearDestinations();
        if(!list)
        {
            continue;
        }
        for(std::size_t ti = 0; ti < list->size(); ++ti)
        {
            const ControllerTransform* ctrl = (*list)[ti].get();
            const std::string key = AmbxPinKey(ctrl);
            if(key.empty())
            {
                continue;
            }
            if(DeviceTypeMatchesChannel(ControllerOpenRgbType(ctrl), channel))
            {
                out[i].SetController(key, true);
            }
        }
    }
    if(!any_seen)
        BindIdentityControllers(out);
}

void ApplyPresetDefault(Settings& s)
{
    const std::map<std::string, DeviceMapArray> profiles = s.game_profiles;
    const std::string active = s.active_game;
    const std::map<std::string, AmbxPin> pins = s.ambx_pins;
    const bool blend = s.max_blend;
    s = Settings{};
    s.game_profiles = profiles;
    s.active_game = active;
    s.ambx_pins = pins;
    s.max_blend = blend;
    BindIdentityControllers(s.devices);
    if(!s.active_game.empty())
    {
        s.game_profiles[s.active_game] = s.devices;
    }
}

void ApplyPresetKeyboardWholeRoom(Settings& s)
{
    const std::map<std::string, DeviceMapArray> profiles = s.game_profiles;
    const std::string active = s.active_game;
    const std::map<std::string, AmbxPin> pins = s.ambx_pins;
    const bool blend = s.max_blend;
    s = Settings{};
    s.game_profiles = profiles;
    s.active_game = active;
    s.ambx_pins = pins;
    s.max_blend = blend;
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        s.devices[i].enabled = false;
        s.devices[i].ClearDestinations();
    }
    DeviceMapping& kb = s.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
    kb.enabled = true;
    kb.SetTarget(TargetDevice::WholeRoom, true);
    if(!s.active_game.empty())
    {
        s.game_profiles[s.active_game] = s.devices;
    }
}

void ApplyPresetAllWholeRoom(Settings& s)
{
    const std::map<std::string, DeviceMapArray> profiles = s.game_profiles;
    const std::string active = s.active_game;
    const std::map<std::string, AmbxPin> pins = s.ambx_pins;
    const bool blend = s.max_blend;
    s = Settings{};
    s.game_profiles = profiles;
    s.active_game = active;
    s.ambx_pins = pins;
    s.max_blend = blend;
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        s.devices[i].enabled = true;
        s.devices[i].ClearDestinations();
        s.devices[i].SetTarget(TargetDevice::WholeRoom, true);
    }
    if(!s.active_game.empty())
    {
        s.game_profiles[s.active_game] = s.devices;
    }
}

RGBColor RenderColor(const GameLightingBridge::LightingSnapshot& snap,
                     float grid_x,
                     float grid_y,
                     float grid_z,
                     float origin_x,
                     float origin_y,
                     float origin_z,
                     const GridContext3D& grid,
                     const Settings& settings,
                     float time_sec)
{
    const FeedMode mode = DetectFeedMode(snap.source);
    const bool ambx_mode = mode == FeedMode::Ambx;
    /* Seat radar + pins: amBX only. Everyone else uses destination maps (default). */
    const bool semantic_map_mode = IsSemanticWashMode(mode);
    const bool icue_cue = mode == FeedMode::Icue && snap.semantic_cue.present;

    if(!snap.has_devices && !icue_cue)
    {
        return (RGBColor)0x00000000;
    }

    const ControllerTransform* ctrl = CurrentShadingController();
    float local_u = 0.5f;
    float local_v = 0.5f;
    /* Custom controllers: each LED carries its real device — sample UV from that, not the parent. */
    RGBControllerInterface* led_controller = nullptr;
    if(ctrl)
    {
        led_controller = ctrl->controller;
        if(!led_controller && ctrl->virtual_controller)
        {
            const int led_idx = MinecraftGame::GetRenderSampleIndex();
            if(led_idx >= 0 && (size_t)led_idx < ctrl->led_positions.size())
            {
                led_controller = ctrl->led_positions[(size_t)led_idx].controller;
            }
        }
    }
    if(ctrl && led_controller)
    {
        ControllerLocalUv01(
            ctrl, ctrl->controller ? nullptr : led_controller, grid_x, grid_y, grid_z, local_u, local_v);
    }

    const float x01 = NormalizeGridAxis01(grid_x, grid.min_x, grid.max_x);
    const float y01 = SampleStratumYNorm01(grid_y, grid, Vector3D{origin_x, origin_y, origin_z});
    const float z01 = NormalizeGridAxis01(grid_z, grid.min_z, grid.max_z);
    const std::string ctrl_key = AmbxPinKey(ctrl);

    RGBColor out = 0;
    bool any = false;

    const bool peripheral_mode = mode == FeedMode::Logitech || mode == FeedMode::Razer;

    const size_t kb_i = static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard);
    const GameLightingBridge::DeviceSample& kb = snap.devices[kb_i];
    const DeviceMapping& kb_map = settings.devices[kb_i];
    const bool kb_matrix_room = peripheral_mode && kb_map.enabled &&
                                kb_map.HasTarget(TargetDevice::WholeRoom) && kb.active && kb.has_grid &&
                                ((int)kb.grid_rows * (int)kb.grid_cols) > 1;

    /* LightFX / iCUE / GameSense: flat Keyboard wash → user destinations (never amBX radar).
     * iCUE with SemanticCue: CgCueMap owns palette/animation/zones when a JSON map exists. */
    if(semantic_map_mode)
    {
        const bool have_kb = kb.active;
        if((!have_kb && !icue_cue) || !kb_map.enabled || !kb_map.HasAnyDestination())
        {
            return (RGBColor)0x00000000;
        }
        const bool hit_controller = !ctrl_key.empty() && kb_map.HasController(ctrl_key);
        bool hit_spatial = false;
        for(TargetDevice dest : kb_map.ListedSpatialTargets())
        {
            if(SpatialTargetApplies(dest, x01, y01))
            {
                hit_spatial = true;
                break;
            }
        }
        if(!hit_controller && !hit_spatial)
        {
            return (RGBColor)0x00000000;
        }
        if(icue_cue)
        {
            const unsigned long long now_ms =
                (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch())
                    .count();
            const float age_sec =
                snap.received_ms > 0 && now_ms >= snap.received_ms
                    ? (float)(now_ms - snap.received_ms) / 1000.f
                    : 0.f;
            CgCueMap::Sample cue_rgb;
            if(CgCueMap::Evaluate(snap, age_sec, time_sec, x01, y01, z01, cue_rgb))
            {
                return MakeRgb(cue_rgb.r, cue_rgb.g, cue_rgb.b);
            }
        }
        /* Flat wash colour from the Keyboard slot — no UV remix, no compass. */
        if(!have_kb)
        {
            return (RGBColor)0x00000000;
        }
        return MakeRgb(kb.r, kb.g, kb.b);
    }

    /* amBX: 9×3 seat radar (+ optional pins). Nothing else enters this path. */
    if(ambx_mode)
    {
        for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
        {
            const GameLightingBridge::DeviceSample& sample = snap.devices[i];
            if(!sample.active || !IsAmbxCubeGrid(sample))
            {
                continue;
            }
            const AmbxPin* pin = nullptr;
            if(ctrl && !settings.ambx_pins.empty())
            {
                const std::map<std::string, AmbxPin>::const_iterator it =
                    settings.ambx_pins.find(ctrl_key);
                if(it != settings.ambx_pins.end())
                {
                    pin = &it->second;
                }
            }
            if(pin && !pin->enabled)
            {
                continue;
            }
            float r, g, b;
            SampleAmbxRadar(sample, grid_x, grid_y, grid_z, origin_x, origin_z, grid, r, g, b,
                            pin ? pin->zone : -1);
            if(pin && pin->brightness < 100)
            {
                const float k = std::clamp(pin->brightness, 0, 100) / 100.f;
                r *= k;
                g *= k;
                b *= k;
            }
            const RGBColor c = MakeRgb(r, g, b);
            out = any ? MaxRgb(out, c) : c;
            any = true;
        }
        return any ? out : (RGBColor)0x00000000;
    }

    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        const GameLightingBridge::DeviceSample& sample = snap.devices[i];
        if(!sample.active)
        {
            continue;
        }

        if(!peripheral_mode)
        {
            continue;
        }

        /* amBX cubes never remix through Logi/Razer destination maps. */
        if(IsAmbxCubeGrid(sample))
        {
            continue;
        }

        const DeviceMapping& map = settings.devices[i];
        if(!map.enabled || !map.HasAnyDestination())
        {
            continue;
        }

        const bool is_chroma_link =
            i == static_cast<std::uint8_t>(GameLightingFormat::DeviceId::ChromaLink);
        const bool hit_controller = !ctrl_key.empty() && map.HasController(ctrl_key);
        bool hit_spatial = false;
        for(TargetDevice dest : map.ListedSpatialTargets())
        {
            if(is_chroma_link && kb_matrix_room && dest == TargetDevice::WholeRoom)
            {
                continue;
            }
            if(SpatialTargetApplies(dest, x01, y01))
            {
                hit_spatial = true;
            }
        }
        if(!hit_controller && !hit_spatial)
        {
            continue;
        }

        float r, g, b;
        if(!hit_controller && hit_spatial)
            SampleChromaGridRoomMood(sample, x01, r, g, b);
        else
            SampleDeviceColor(sample, local_u, local_v, r, g, b);
        const RGBColor c = MakeRgb(r, g, b);
        if(!any)
        {
            out = c;
            any = true;
        }
        else if(settings.max_blend)
        {
            out = MaxRgb(out, c);
        }
    }

    return any ? out : (RGBColor)0x00000000;
}

} // namespace GameWrapperCapture
