// SPDX-License-Identifier: GPL-2.0-only

#include "GameWrapperCapture.h"
#include "ControllerLayout3D.h"
#include "Geometry3DUtils.h"
#include "LEDPosition3D.h"
#include "VirtualController3D.h"
#include "SpatialEffect3D.h"
#include "SpatialLighting/SpatialLightingSceneProvider.h"
#include "../Minecraft/MinecraftGame.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <vector>

namespace GameWrapperCapture
{
namespace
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
    const auto* transforms = provider->controllers();
    if(!transforms || idx < 0 || idx >= (int)transforms->size())
    {
        return nullptr;
    }
    return (*transforms)[(size_t)idx].get();
}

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

static void ControllerLocalUv01(const ControllerTransform* ctrl,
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

    /* A custom (virtual) controller holds several real devices (keyboard + mouse …).
     * UV must span the LED's own device, not the whole layout, or a keyboard's 21×6
     * game bitmap is stretched across everything in the custom controller. */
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

/** Brightest non-black cell — wash / failsafe when UV lands on an empty cube slot. */
static bool SampleAmbxCubeAnyLit(const GameLightingBridge::DeviceSample& sample,
                                 float& out_r,
                                 float& out_g,
                                 float& out_b)
{
    float best = -1.f;
    out_r = out_g = out_b = 0.f;
    for(int i = 0; i < 27; ++i)
    {
        const float r = sample.grid_rgb[(size_t)i * 3u + 0] / 255.0f;
        const float g = sample.grid_rgb[(size_t)i * 3u + 1] / 255.0f;
        const float b = sample.grid_rgb[(size_t)i * 3u + 2] / 255.0f;
        const float lum = r + g + b;
        if(lum > best)
        {
            best = lum;
            out_r = r;
            out_g = g;
            out_b = b;
        }
    }
    return best > 0.02f;
}

/** amBX room radar, as the Philips software placed devices: every light belongs to
 *  the compass direction it sits in seen from the seat (Spatial Anchor) — eight
 *  45° wedges, N = front wall (Z min), E = +X — plus C at the seat itself, and
 *  a height band (Top / Middle / Bottom). Distances are normalised to the walls
 *  on each side of the seat, so room corners are the diagonals even when the
 *  seat is off-centre. Neighbouring wedges blend only across a narrow band at
 *  their shared edge so each direction reads as itself, not as a muddy mix. */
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

/** Chroma keyboard/matrix → room: ONE mood colour for the whole room.
 *  Obduction (and similar) run spectrum waves across the keyboard; L/R lerp
 *  still painted a rainbow across the room on every colour change. Use the
 *  center column band so the room tracks the wave over time, not over space.
 *  The physical keyboard still gets the full grid via peripheral UV sampling. */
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

static void SampleDeviceColor(const GameLightingBridge::DeviceSample& sample,
                              float u01,
                              float v01,
                              float& out_r,
                              float& out_g,
                              float& out_b,
                              float depth01 = 0.5f,
                              bool flatten_ambx_heights = false)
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
    const float d = std::clamp(depth01, 0.0f, 1.0f);

    if(IsAmbxCubeGrid(sample))
    {
        /* Room: X west→east (u), Z front→back (d). amBX North faces the Front wall
           (Z=min, d=0); South is the back wall (Z=max). Was inverted (1-d). */
        const int compass_row = std::clamp((int)std::lround(d * 2.0f), 0, 2);
        const int col = std::clamp((int)std::lround(u * 2.0f), 0, 2);
        if(flatten_ambx_heights)
        {
            /* Peripheral / 2D UV: max-blend Top+Mid+Bot at this compass cell. */
            out_r = out_g = out_b = 0.f;
            for(int layer = 0; layer < 3; ++layer)
            {
                float r, g, b;
                ReadGridCell(sample, layer * 3 + compass_row, col, r, g, b);
                out_r = std::max(out_r, r);
                out_g = std::max(out_g, g);
                out_b = std::max(out_b, b);
            }
            /* No any-lit fallback — that painted the whole device one colour. */
            return;
        }

        /* Spatial: v = height (0 floor → 1 ceiling) → stratum 2 Bottom … 0 Top.
           Only this compass cell (max across heights). Never SampleAmbxCubeAnyLit —
           that made the whole room grid one colour when a single direction was lit. */
        out_r = out_g = out_b = 0.f;
        for(int L = 0; L < 3; ++L)
        {
            float r, g, b;
            ReadGridCell(sample, L * 3 + compass_row, col, r, g, b);
            out_r = std::max(out_r, r);
            out_g = std::max(out_g, g);
            out_b = std::max(out_b, b);
        }
        return;
    }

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

} // namespace

bool IsAmbxCubeGrid(const GameLightingBridge::DeviceSample& sample)
{
    return sample.has_grid && sample.grid_rows == 9 && sample.grid_cols == 3;
}

bool IsAmbxSource(const std::string& source)
{
    const std::string key = NormalizeGameKey(source);
    if(key.size() < 4)
    {
        return false;
    }
    char a[4];
    for(int i = 0; i < 4; ++i)
    {
        a[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[static_cast<size_t>(i)])));
    }
    return a[0] == 'a' && a[1] == 'm' && a[2] == 'b' && a[3] == 'x';
}

bool IsLightFxSource(const std::string& source)
{
    const std::string key = NormalizeGameKey(source);
    if(key.size() < 4)
    {
        return false;
    }
    char a[4];
    for(int i = 0; i < 4; ++i)
    {
        a[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[static_cast<size_t>(i)])));
    }
    return a[0] == 'l' && a[1] == 'f' && a[2] == 'x' && a[3] == ':';
}

bool IsLogitechSource(const std::string& source)
{
    const std::string key = NormalizeGameKey(source);
    if(key.size() < 5)
    {
        return false;
    }
    char a[5];
    for(int i = 0; i < 5; ++i)
    {
        a[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[static_cast<size_t>(i)])));
    }
    return a[0] == 'l' && a[1] == 'o' && a[2] == 'g' && a[3] == 'i' && a[4] == ':';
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
    return "Razer Chroma";
}

bool IsAmbxLive(const GameLightingBridge::LightingSnapshot& snap)
{
    if(IsAmbxSource(snap.source) || IsLightFxSource(snap.source))
    {
        return true;
    }
    if(IsLogitechSource(snap.source))
    {
        return false;
    }
    if(!snap.has_devices)
    {
        return false;
    }
    const GameLightingBridge::DeviceSample& kb =
        snap.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
    return kb.active && IsAmbxCubeGrid(kb);
}

bool IsPeripheralTarget(TargetDevice target)
{
    switch(target)
    {
        case TargetDevice::Keyboard:
        case TargetDevice::Mouse:
        case TargetDevice::Mousepad:
        case TargetDevice::Headset:
        case TargetDevice::Keypad:
        case TargetDevice::RoomLights:
            return true;
        default:
            return false;
    }
}

bool IsSpatialTarget(TargetDevice target)
{
    switch(target)
    {
        case TargetDevice::WholeRoom:
        case TargetDevice::Desk:
        case TargetDevice::Floor:
        case TargetDevice::Ceiling:
        case TargetDevice::Left:
        case TargetDevice::Right:
            return true;
        default:
            return false;
    }
}

bool ControllerMatchesTarget(device_type type, TargetDevice target)
{
    switch(target)
    {
        case TargetDevice::Off:
            return false;
        case TargetDevice::Keyboard:
            return type == DEVICE_TYPE_KEYBOARD || type == DEVICE_TYPE_LAPTOP;
        case TargetDevice::Mouse:
            return type == DEVICE_TYPE_MOUSE;
        case TargetDevice::Mousepad:
            return type == DEVICE_TYPE_MOUSEMAT;
        case TargetDevice::Headset:
            return type == DEVICE_TYPE_HEADSET || type == DEVICE_TYPE_HEADSET_STAND;
        case TargetDevice::Keypad:
            return type == DEVICE_TYPE_KEYPAD;
        case TargetDevice::RoomLights:
            (void)type;
            return true; /* any controller */
        default:
            return false;
    }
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

std::string NormalizeGameKey(const std::string& source)
{
    if(source.empty())
    {
        return {};
    }
    std::string s = source;
    const auto slash = s.find_last_of("/\\");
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

/** Old default / UI: Keyboard → whole room (no Keyboard dest) → upgrade. */
static bool IsKeyboardOnlyWholeRoomMap(const DeviceMapArray& m)
{
    const size_t kb_i = static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard);
    if(!m[kb_i].enabled || !m[kb_i].HasTarget(TargetDevice::WholeRoom))
        return false;
    /* Already has Keyboard dest — user intentionally mixed room + keys. */
    if(m[kb_i].HasTarget(TargetDevice::Keyboard))
        return false;
    return true;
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

    auto maybe_upgrade_keyboard_only = [&]() {
        if(!snap_for_new || !snap_for_new->has_devices)
            return;
        if(!IsKeyboardOnlyWholeRoomMap(settings.devices))
            return;
        ApplySeenChannelsDefault(settings.devices, *snap_for_new);
        settings.game_profiles[key] = settings.devices;
    };

    if(settings.active_game == key)
    {
        maybe_upgrade_keyboard_only();
        settings.game_profiles[key] = settings.devices;
        return;
    }
    if(!settings.active_game.empty())
    {
        settings.game_profiles[settings.active_game] = settings.devices;
    }
    settings.active_game = key;
    const auto it = settings.game_profiles.find(key);
    if(it != settings.game_profiles.end())
    {
        settings.devices = it->second;
        maybe_upgrade_keyboard_only();
    }
    else
    {
        if(snap_for_new)
        {
            ApplySeenChannelsDefault(settings.devices, *snap_for_new);
        }
        else
        {
            Settings::ApplyIdentityMap(settings.devices);
        }
        settings.game_profiles[key] = settings.devices;
    }
}

void ApplySeenChannelsDefault(DeviceMapArray& out, const GameLightingBridge::LightingSnapshot& snap)
{
    /* Follow the game: each live Chroma channel → its matching controller.
     * Dropdown default is peripheral identity — not whole room. */
    Settings::ApplyIdentityMap(out);
    if(!snap.has_devices)
        return;

    bool any_seen = false;
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        const bool seen = snap.devices[i].active;
        out[i].enabled = seen;
        any_seen = any_seen || seen;
    }
    if(!any_seen)
        Settings::ApplyIdentityMap(out);
}

void ApplyPresetDefault(Settings& s)
{
    const auto profiles = s.game_profiles;
    const auto active = s.active_game;
    s = Settings{};
    s.game_profiles = profiles;
    s.active_game = active;
    Settings::ApplyIdentityMap(s.devices);
    if(!s.active_game.empty())
    {
        s.game_profiles[s.active_game] = s.devices;
    }
}

void ApplyPresetPeripheralIdentity(Settings& s)
{
    ApplyPresetDefault(s); /* identity map is already peripheral */
}

void ApplyPresetKeyboardWholeRoom(Settings& s)
{
    ApplyPresetDefault(s);
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        s.devices[i].enabled = false;
        s.devices[i].ClearTargets();
        s.devices[i].SetTarget(TargetDevice::WholeRoom, true);
    }
    DeviceMapping& kb = s.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
    kb.enabled = true;
    if(!s.active_game.empty())
    {
        s.game_profiles[s.active_game] = s.devices;
    }
}

void ApplyPresetAllWholeRoom(Settings& s)
{
    ApplyPresetDefault(s);
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        s.devices[i].enabled = true;
        s.devices[i].ClearTargets();
        s.devices[i].SetTarget(TargetDevice::WholeRoom, true);
    }
    if(!s.active_game.empty())
    {
        s.game_profiles[s.active_game] = s.devices;
    }
}

void ApplyPresetAmbxCube(Settings& s)
{
    ApplyPresetDefault(s);
    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        s.devices[i].enabled = false;
        s.devices[i].ClearTargets();
        s.devices[i].SetTarget(TargetDevice::WholeRoom, true);
    }
    DeviceMapping& kb = s.devices[static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard)];
    kb.enabled = true;
    if(!s.active_game.empty())
    {
        s.game_profiles[s.active_game] = s.devices;
    }
}

std::string AmbxPinKey(const ControllerTransform* ctrl)
{
    if(!ctrl)
        return {};
    if(ctrl->virtual_controller)
        return "custom:" + ctrl->virtual_controller->GetName();
    if(!ctrl->controller)
        return {};
    std::string key = ctrl->controller->GetName() + "@" + ctrl->controller->GetLocation();
    if(ctrl->granularity != 0 && ctrl->item_idx >= 0)
        key += "#" + std::to_string(ctrl->granularity) + ":" + std::to_string(ctrl->item_idx);
    return key;
}

RGBColor RenderColor(const GameLightingBridge::LightingSnapshot& snap,
                     float grid_x,
                     float grid_y,
                     float grid_z,
                     float origin_x,
                     float origin_y,
                     float origin_z,
                     const GridContext3D& grid,
                     const Settings& settings)
{
    if(!snap.has_devices)
    {
        return (RGBColor)0x00000000;
    }

    const ControllerTransform* ctrl = CurrentShadingController();
    device_type ctrl_type = DEVICE_TYPE_UNKNOWN;
    float local_u = 0.5f;
    float local_v = 0.5f;
    /* The device this LED belongs to. A custom (virtual) controller — how most
     * keyboards sit in a layout — has no controller of its own; each LED carries
     * its real device. Without this the keyboard never matched the Keyboard
     * destination and fell back to the one-colour wash. */
    RGBControllerInterface* led_controller = nullptr;
    if(ctrl)
    {
        led_controller = ctrl->controller;
        if(!led_controller && ctrl->virtual_controller)
        {
            const int led_idx = MinecraftGame::GetRenderSampleIndex();
            if(led_idx >= 0 && (size_t)led_idx < ctrl->led_positions.size())
                led_controller = ctrl->led_positions[(size_t)led_idx].controller;
        }
    }
    if(ctrl && led_controller)
    {
        ctrl_type = led_controller->GetDeviceType();
        ControllerLocalUv01(
            ctrl, ctrl->controller ? nullptr : led_controller, grid_x, grid_y, grid_z, local_u, local_v);
    }

    const float x01 = NormalizeGridAxis01(grid_x, grid.min_x, grid.max_x);
    const float y01 = SampleStratumYNorm01(grid_y, grid, Vector3D{origin_x, origin_y, origin_z});

    RGBColor out = 0;
    bool any = false;
    RGBColor wash = 0;
    bool have_wash = false;
    RGBColor room_any = 0;
    bool have_room_any = false;
    int wash_cells = -1;

    /* amBX / LightFX: only the 9×3 cube — ignore leftover Chroma/Logitech matrices. */
    const bool ambx_only = IsAmbxSource(snap.source) || IsLightFxSource(snap.source);

    for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
    {
        const GameLightingBridge::DeviceSample& sample = snap.devices[i];
        if(!sample.active)
        {
            continue;
        }
        /* amBX feed: only the 9×3 cube — ignore leftover Chroma matrices. */
        if(ambx_only && !IsAmbxCubeGrid(sample))
        {
            continue;
        }
        /* amBX is a room format: every LED (room or peripheral) takes the radar
         * colour of where it sits, as Philips placed devices by location. The
         * Chroma device→destination mapping does not apply (its default sends the
         * cube's channel to keyboards only, which left the room dark). */
        if(IsAmbxCubeGrid(sample))
        {
            const AmbxPin* pin = nullptr;
            if(ctrl && !settings.ambx_pins.empty())
            {
                const auto it = settings.ambx_pins.find(AmbxPinKey(ctrl));
                if(it != settings.ambx_pins.end())
                    pin = &it->second;
            }
            if(pin && !pin->enabled)
            {
                continue;
            }
            float r, g, b;
            SampleAmbxRadar(sample, grid_x, grid_y, grid_z, origin_x, origin_z, grid, r, g, b, pin ? pin->zone : -1);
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
            continue;
        }

        const bool is_chroma_link =
            i == static_cast<std::uint8_t>(GameLightingFormat::DeviceId::ChromaLink);
        const size_t kb_i = static_cast<size_t>(GameLightingFormat::DeviceId::Keyboard);
        const GameLightingBridge::DeviceSample& kb = snap.devices[kb_i];
        const DeviceMapping& kb_map = settings.devices[kb_i];
        const bool kb_matrix_room = kb_map.enabled && kb_map.HasTarget(TargetDevice::WholeRoom) &&
                                    kb.active && kb.has_grid &&
                                    ((int)kb.grid_rows * (int)kb.grid_cols) > 1;

        /* Failsafe wash: prefer densest grid (keyboard over ChromaLink). Never for
         * the amBX cube — it painted unmapped LEDs one colour (whole-room blob);
         * amBX lights only what the compass radar places. */
        const int cells = sample.has_grid ? (int)sample.grid_rows * (int)sample.grid_cols : 1;
        if(cells >= wash_cells && !IsAmbxCubeGrid(sample))
        {
            RGBColor candidate = MakeRgb(sample.r, sample.g, sample.b);
            if(candidate == 0 && sample.has_grid)
            {
                float wr, wg, wb;
                if(IsAmbxCubeGrid(sample))
                {
                    SampleAmbxCubeAnyLit(sample, wr, wg, wb);
                }
                else
                {
                    SampleDeviceColor(sample, 0.5f, 0.5f, wr, wg, wb);
                }
                candidate = MakeRgb(wr, wg, wb);
            }
            if(candidate != 0 || !have_wash)
            {
                wash = candidate;
                have_wash = (candidate != 0);
                wash_cells = cells;
            }
        }

        const DeviceMapping& map = settings.devices[i];
        if(!map.enabled || !map.HasAnyTarget())
        {
            continue;
        }

        bool hit_peripheral = false;
        bool hit_room_any = false; /* "Room lights" = any controller; weaker than a named device */
        bool hit_spatial = false;
        for(TargetDevice dest : map.ListedTargets())
        {
            /* Link + keyboard WholeRoom: ignore Link's WholeRoom so it cannot
             * max-blend over the mood; Floor/Ceiling/peripheral Link still hit. */
            if(is_chroma_link && kb_matrix_room && dest == TargetDevice::WholeRoom)
            {
                continue;
            }
            if(IsPeripheralTarget(dest))
            {
                if(ctrl && led_controller && ControllerMatchesTarget(ctrl_type, dest))
                {
                    if(dest == TargetDevice::RoomLights)
                        hit_room_any = true;
                    else
                        hit_peripheral = true;
                }
            }
            else if(IsSpatialTarget(dest))
            {
                if(SpatialTargetApplies(dest, x01, y01))
                {
                    hit_spatial = true;
                }
            }
        }
        if(!hit_peripheral && !hit_room_any && !hit_spatial)
        {
            continue;
        }
        /* An "any controller" hit must not out-rank a channel that targets this LED's own
         * device type just because it comes earlier in the device order. */
        const bool room_any_only = hit_room_any && !hit_peripheral && !hit_spatial && !settings.max_blend;
        const bool device_sample = hit_peripheral || hit_room_any;

        float sample_u = local_u;
        float sample_v = local_v;
        float sample_d = 0.5f;
        bool flatten_heights = false;
        bool chroma_room_mood = false;
        bool ambx_radar = false;
        /* Faithful device first: if this LED is the matching peripheral, sample
         * the game's grid/solid on device UV. Room mood only for spatial-only. */
        if(device_sample)
        {
            if(IsAmbxCubeGrid(sample))
            {
                sample_u = local_u;
                sample_v = 0.5f;
                sample_d = local_v;
                flatten_heights = true;
            }
            else
            {
                sample_u = local_u;
                sample_v = local_v;
                sample_d = 0.5f;
            }
        }
        else if(hit_spatial)
        {
            if(IsAmbxCubeGrid(sample))
            {
                ambx_radar = true;
            }
            else
            {
                /* Chroma DeviceGrid on spatial targets: mood wash (soft L→R),
                 * not keyboard-key UV splat across the room. */
                chroma_room_mood = true;
                sample_u = x01;
            }
        }

        float r, g, b;
        if(ambx_radar)
            SampleAmbxRadar(sample, grid_x, grid_y, grid_z, origin_x, origin_z, grid, r, g, b);
        else if(chroma_room_mood)
            SampleChromaGridRoomMood(sample, sample_u, r, g, b);
        else
            SampleDeviceColor(sample, sample_u, sample_v, r, g, b, sample_d, flatten_heights);
        const RGBColor c = MakeRgb(r, g, b);
        if(room_any_only)
        {
            if(!have_room_any)
            {
                room_any = c;
                have_room_any = true;
            }
            continue;
        }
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

    if(any)
    {
        return out;
    }
    if(have_room_any)
    {
        return room_any;
    }
    if(have_wash)
    {
        return wash;
    }
    return (RGBColor)0x00000000;
}

} // namespace GameWrapperCapture
