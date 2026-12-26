// SPDX-License-Identifier: GPL-2.0-or-later

#include "RoomSampleConfigPublisher.h"
#include "RoomSampleFrameProtocol.h"
#include "Minecraft/MinecraftGameSettings.h"
#include "SpatialEffect3D.h"
#include "PluginLog.h"
#include "DisplayPlaneManager.h"
#include "DisplayPlane3D.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstddef>
#include <algorithm>
#include <mutex>
#include <unordered_set>
#include <vector>

static std::mutex g_mu;
static bool g_has_publish_room_grid = false;
static GridContext3D g_publish_room_grid(0, 1, 0, 1, 0, 1, 10.0f);
static std::vector<float> g_frame_led_xyz;
static std::uint64_t g_frame_led_revision = 0; /* bumped when the LED positions are replaced */
/* The config as the mod receives it (ConfigHeader + LED texel indices), under g_mu. */
static std::vector<unsigned char> g_config_bytes;
/* Steady-clock ms of the last PublishIfNeeded call: a Room Ambilight layer is running. */
static std::atomic<unsigned long long> g_last_publish_call_ms{0};
/* Steady-clock ms the room grid last drew the game. */
static std::atomic<unsigned long long> g_grid_drawn_ms{0};

static unsigned long long NowMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

/** Cubemap texels covering each mapped LED direction (nearest). */
static void BuildImportantCubemapTexels(const RoomSampleFrameProtocol::ConfigHeader& hdr,
                                        const std::vector<float>& led_xyz,
                                        std::vector<std::uint32_t>& out)
{
    out.clear();
    if(led_xyz.size() < 3
       || !RoomSampleFrameProtocol::IsCubemapLayout(hdr.size_x, hdr.size_y, hdr.size_z, hdr.flags))
    {
        return;
    }

    const int face_size = hdr.size_x;
    const float scale = std::clamp(hdr.room_to_world_scale, 0.005f, 0.80f);
    const float eff_ox = hdr.effect_origin_x;
    const float eff_oy = hdr.effect_origin_y;
    const float eff_oz = hdr.effect_origin_z;
    const std::size_t led_count = led_xyz.size() / 3u;
    // Even stride when denser than the unique-texel budget — first-N left lower wallpaper rows black.
    const std::size_t step = std::max<std::size_t>(
        1u, (led_count + RoomSampleFrameProtocol::kMaxImportantCells - 1u)
                / RoomSampleFrameProtocol::kMaxImportantCells);

    std::unordered_set<std::uint32_t> unique;
    unique.reserve(std::min(led_count / step + 8u, (std::size_t)RoomSampleFrameProtocol::kMaxImportantCells));

    auto mark = [&](int face, int iu, int iv) {
        if(face < 0 || face >= RoomSampleFrameProtocol::kCubemapFaceCount || iu < 0 || iv < 0
           || iu >= face_size || iv >= face_size)
        {
            return;
        }
        const std::uint32_t flat =
            (std::uint32_t)(((std::size_t)iu * (std::size_t)face_size + (std::size_t)iv)
                                * (std::size_t)RoomSampleFrameProtocol::kCubemapFaceCount
                            + (std::size_t)face);
        unique.insert(flat);
    };

    for(std::size_t li = 0; li < led_count; li += step)
    {
        const std::size_t i = li * 3u;
        float dx = (led_xyz[i] - eff_ox) * scale;
        float dy = (led_xyz[i + 1] - eff_oy) * scale;
        float dz = (eff_oz - led_xyz[i + 2]) * scale;
        RoomSampleFrameProtocol::ApplyHeading(hdr.heading_offset_deg, dx, dz);
        const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if(len <= 1e-5f)
        {
            continue;
        }
        dx /= len;
        dy /= len;
        dz /= len;

        int face = 0;
        float u = 0.0f;
        float v = 0.0f;
        RoomSampleFrameProtocol::DirectionToCubemapUv(dx, dy, dz, face, u, v);

        const float gu = u * (float)face_size - 0.5f;
        const float gv = v * (float)face_size - 0.5f;
        const int iu = std::clamp((int)std::lround(gu), 0, face_size - 1);
        const int iv = std::clamp((int)std::lround(gv), 0, face_size - 1);
        mark(face, iu, iv);

        if(unique.size() >= RoomSampleFrameProtocol::kMaxImportantCells)
        {
            break;
        }
    }

    out.assign(unique.begin(), unique.end());
    std::sort(out.begin(), out.end());
}

/** The directions all around the room grid needs, next to the lights'. */
static void AddGridTexels(int face_size, std::vector<std::uint32_t>& cells)
{
    constexpr int kEdge = RoomSampleFrameProtocol::kGridCubeEdge;
    constexpr int kFaces = RoomSampleFrameProtocol::kCubemapFaceCount;
    if(cells.size() + (std::size_t)(kEdge * kEdge * kFaces) > RoomSampleFrameProtocol::kMaxImportantCells)
    {
        return;
    }
    for(int face = 0; face < kFaces; ++face)
    {
        for(int x = 0; x < kEdge; ++x)
        {
            for(int y = 0; y < kEdge; ++y)
            {
                cells.push_back(RoomSampleFrameProtocol::GridTexelFlat(face, x, y, face_size));
            }
        }
    }
    std::sort(cells.begin(), cells.end());
    cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
}

static std::uint32_t HashConfig(const RoomSampleFrameProtocol::ConfigHeader& h,
                                const std::vector<std::uint32_t>& important_cells)
{
    std::uint32_t hash = 2166136261u;
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(&h);
    for(std::size_t i = offsetof(RoomSampleFrameProtocol::ConfigHeader, config_id);
        i < sizeof(RoomSampleFrameProtocol::ConfigHeader);
        ++i)
    {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    for(std::uint32_t cell : important_cells)
    {
        hash ^= cell & 0xFFu;
        hash *= 16777619u;
        hash ^= (cell >> 8) & 0xFFu;
        hash *= 16777619u;
        hash ^= (cell >> 16) & 0xFFu;
        hash *= 16777619u;
        hash ^= (cell >> 24) & 0xFFu;
        hash *= 16777619u;
    }
    return hash;
}

namespace RoomSampleConfigPublisher
{
static RoomSampleFrameProtocol::ConfigHeader g_last_config{};
static bool g_has_last_config = false;

void SetPublishRoomGrid(const GridContext3D& room_grid)
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_publish_room_grid = room_grid;
    g_has_publish_room_grid = true;
}

void SetFrameLedRoomPositions(const float* xyz_triplets, std::size_t triplet_count)
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_frame_led_xyz.clear();
    ++g_frame_led_revision;
    if(xyz_triplets == nullptr || triplet_count == 0)
    {
        return;
    }
    const std::size_t max_triplets = RoomSampleFrameProtocol::kMaxLedPositions;
    const std::size_t n = std::min(triplet_count, max_triplets);
    g_frame_led_xyz.assign(xyz_triplets, xyz_triplets + n * 3u);
}

void NoteGridDrawn()
{
    g_grid_drawn_ms.store(NowMs(), std::memory_order_relaxed);
}

void PublishIfNeeded(const GridContext3D& grid,
                     const MinecraftGame::Settings& settings,
                     float effect_origin_x,
                     float effect_origin_y,
                     float effect_origin_z,
                     float room_to_world_scale)
{
    static std::uint32_t last_hash = 0;
    static std::uint64_t last_input_key = 0;
    static bool have_written = false;
    const unsigned long long now = NowMs();
    g_last_publish_call_ms.store(now, std::memory_order_relaxed);
    const bool grid_shows = now - std::min(now, g_grid_drawn_ms.load(std::memory_order_relaxed)) < 2000ULL;

    GridContext3D publish_grid = grid;
    std::uint64_t led_revision = 0;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if(g_has_publish_room_grid)
        {
            // Always size/map against the global room grid, never a zone-local effect grid.
            publish_grid = g_publish_room_grid;
        }
        led_revision = g_frame_led_revision;
    }

    /*-----------------------------------------------------*\
    | Facing display: worked out first because its position  |
    | is one of the inputs below.                            |
    \*-----------------------------------------------------*/
    const DisplayPlane3D* facing_pick = nullptr;
    if(settings.room_ambilight_facing == 1)
    {
        for(DisplayPlane3D* p : DisplayPlaneManager::instance()->GetDisplayPlanes())
        {
            if(p && (settings.room_ambilight_facing_display_id < 0 || p->GetId() == settings.room_ambilight_facing_display_id))
            {
                facing_pick = p;
                break;
            }
        }
    }

    /*-----------------------------------------------------*\
    | This runs every LED frame. When nothing it depends on |
    | changed, skip rebuilding the config (copying every    |
    | LED and mapping it to the cubemap). The mod asks for  |
    | it through OpenRGB's SDK server (GetConfigForMod).    |
    \*-----------------------------------------------------*/
    std::uint64_t input_key = 0;
    {
        std::uint64_t k = 1469598103934665603ull;
        auto mix = [&k](const void* p, std::size_t n) {
            const unsigned char* b = static_cast<const unsigned char*>(p);
            for(std::size_t i = 0; i < n; i++)
            {
                k = (k ^ b[i]) * 1099511628211ull;
            }
        };
        const float in_f[] = {publish_grid.min_x, publish_grid.max_x, publish_grid.min_y, publish_grid.max_y,
                              publish_grid.min_z, publish_grid.max_z, effect_origin_x, effect_origin_y,
                              effect_origin_z, room_to_world_scale,
                              facing_pick ? facing_pick->GetTransform().position.x : 0.0f,
                              facing_pick ? facing_pick->GetTransform().position.z : 0.0f};
        const int in_i[] = {settings.room_ambilight_facing, settings.room_ambilight_facing_display_id,
                            settings.room_ambilight_six_view_size, settings.room_ambilight_six_view_read,
                            facing_pick ? 1 : 0, grid_shows ? 1 : 0};
        mix(&led_revision, sizeof(led_revision));
        mix(in_f, sizeof(in_f));
        mix(in_i, sizeof(in_i));
        if(have_written && k == last_input_key)
        {
            return;
        }
        input_key = k;
    }

    std::vector<float> led_xyz;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        led_xyz = g_frame_led_xyz;
    }

    const float span_x = std::max(1e-3f, publish_grid.max_x - publish_grid.min_x);
    const float span_y = std::max(1e-3f, publish_grid.max_y - publish_grid.min_y);
    const float span_z = std::max(1e-3f, publish_grid.max_z - publish_grid.min_z);

    const int face = RoomSampleFrameProtocol::kCubemapFaceSizeMax;
    const int nx = face;
    const int ny = face;
    const int nz = RoomSampleFrameProtocol::kCubemapFaceCount;

    RoomSampleFrameProtocol::ConfigHeader hdr{};
    hdr.magic = RoomSampleFrameProtocol::kConfigMagic;
    hdr.version = RoomSampleFrameProtocol::kVersion;
    hdr.header_bytes = RoomSampleFrameProtocol::kConfigHeaderBytes;
    hdr.sequence = 2;
    hdr.config_id = 0;
    hdr.flags = RoomSampleFrameProtocol::kFlagEnabled | RoomSampleFrameProtocol::kFlagCubemap;
    hdr.target_cells = (std::uint32_t)((std::size_t)nx * (std::size_t)ny * (std::size_t)nz);
    hdr.size_x = nx;
    hdr.size_y = ny;
    hdr.size_z = nz;
    hdr.room_min_x = publish_grid.min_x;
    hdr.room_min_y = publish_grid.min_y;
    hdr.room_min_z = publish_grid.min_z;
    hdr.room_max_x = publish_grid.max_x;
    hdr.room_max_y = publish_grid.max_y;
    hdr.room_max_z = publish_grid.max_z;
    hdr.effect_origin_x = effect_origin_x;
    hdr.effect_origin_y = effect_origin_y;
    hdr.effect_origin_z = effect_origin_z;
    hdr.room_to_world_scale = std::clamp(room_to_world_scale, 0.005f, 0.80f);
    /* Facing: room forward points from the origin (your head) to the chosen display's centre. */
    hdr.heading_offset_deg = 0.0f;
    if(facing_pick)
    {
        const float right = facing_pick->GetTransform().position.x - effect_origin_x;
        const float forward = effect_origin_z - facing_pick->GetTransform().position.z;
        if(std::fabs(right) + std::fabs(forward) > 1e-3f)
        {
            hdr.heading_offset_deg = std::atan2(right, forward) * 180.0f / 3.14159265358979f;
        }
    }

    const std::uint32_t options = RoomSampleFrameProtocol::kOptSixView;
    std::memcpy(hdr.reserved + RoomSampleFrameProtocol::kReservedOptionsOffset, &options, sizeof(options));
    const std::uint32_t six_size = (std::uint32_t)std::clamp(settings.room_ambilight_six_view_size, 32, 2048);
    std::memcpy(hdr.reserved + RoomSampleFrameProtocol::kReservedSixViewSizeOffset, &six_size, sizeof(six_size));
    const std::uint32_t six_read = (std::uint32_t)std::clamp(settings.room_ambilight_six_view_read, 64, 1024);
    std::memcpy(hdr.reserved + RoomSampleFrameProtocol::kReservedSixViewReadOffset, &six_read, sizeof(six_read));

    std::vector<std::uint32_t> important_cells;
    BuildImportantCubemapTexels(hdr, led_xyz, important_cells);
    const std::size_t mapped_texels = important_cells.size();
    if(grid_shows)
    {
        AddGridTexels(face, important_cells);
    }
    if(!important_cells.empty())
    {
        hdr.flags |= RoomSampleFrameProtocol::kFlagImportantCells;
        const std::uint32_t count = (std::uint32_t)important_cells.size();
        std::memcpy(hdr.reserved + RoomSampleFrameProtocol::kReservedImportantCountOffset,
                    &count,
                    sizeof(count));
        const std::uint32_t lights = (std::uint32_t)mapped_texels;
        std::memcpy(hdr.reserved + RoomSampleFrameProtocol::kReservedLightCountOffset, &lights, sizeof(lights));
    }

    const std::uint32_t hash = HashConfig(hdr, important_cells);
    if(have_written && hash == last_hash)
    {
        last_input_key = input_key; /* new inputs, same config as already published */
        return;
    }

    /* Never 0: the mod asks with 0 when it has no config yet. */
    hdr.config_id = hash != 0 ? hash : 1u;
    std::vector<unsigned char> bytes(sizeof(hdr) + important_cells.size() * sizeof(std::uint32_t));
    std::memcpy(bytes.data(), &hdr, sizeof(hdr));
    if(!important_cells.empty())
    {
        std::memcpy(bytes.data() + sizeof(hdr), important_cells.data(), important_cells.size() * sizeof(std::uint32_t));
    }
    have_written = true;
    last_input_key = input_key;

    {
        /* Read from OpenRGB's SDK threads (the mod) and the status card too. */
        std::lock_guard<std::mutex> lock(g_mu);
        g_last_config = hdr;
        g_has_last_config = true;
        g_config_bytes.swap(bytes);
    }

    LOG_INFO("[3DSpatial] room config published (pictures %u px, config id %u, scale %.4f, "
             "room spans %.1f/%.1f/%.1f, layout LEDs %zu, mapped LED texels %zu)",
             six_size,
             hdr.config_id,
             hdr.room_to_world_scale,
             span_x,
             span_y,
             span_z,
             led_xyz.size() / 3u,
             mapped_texels);
    if(led_xyz.size() / 3u > mapped_texels)
    {
        LOG_INFO("[3DSpatial] room config: layout LEDs exceed unique mapped texels — "
                 "dense wallpaper rows share neighbours (cap %u)",
                 RoomSampleFrameProtocol::kMaxImportantCells);
    }

    last_hash = hash;
}

std::uint32_t GetConfigForMod(std::uint32_t known_config_id, std::vector<unsigned char>& out)
{
    out.clear();
    /* No Room Ambilight layer has run for 2 s: tell the mod to stop drawing pictures. */
    if(NowMs() - g_last_publish_call_ms.load(std::memory_order_relaxed) > 2000ULL)
    {
        return RoomSampleFrameProtocol::kSdkConfigOff;
    }
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_has_last_config || g_config_bytes.empty() || (g_last_config.flags & RoomSampleFrameProtocol::kFlagEnabled) == 0)
    {
        return RoomSampleFrameProtocol::kSdkConfigOff;
    }
    if(known_config_id == g_last_config.config_id)
    {
        return RoomSampleFrameProtocol::kSdkConfigUnchanged;
    }
    out = g_config_bytes;
    return RoomSampleFrameProtocol::kSdkConfigFollows;
}

bool GetLastPublishedConfig(RoomSampleFrameProtocol::ConfigHeader& out)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_has_last_config)
    {
        return false;
    }
    out = g_last_config;
    return (out.flags & RoomSampleFrameProtocol::kFlagEnabled) != 0;
}

}
