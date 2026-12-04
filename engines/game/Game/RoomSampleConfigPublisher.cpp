// SPDX-License-Identifier: GPL-2.0-or-later

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "RoomSampleConfigPublisher.h"
#include "RoomSampleFrameProtocol.h"
#include "RoomSampleShmPaths.h"
#include "Minecraft/MinecraftGameSettings.h"
#include "SpatialEffect3D.h"
#include "PluginLog.h"
#include "DisplayPlaneManager.h"
#include "DisplayPlane3D.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <cstddef>
#include <algorithm>
#include <mutex>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <cstdio>
#include <fstream>
#endif

namespace
{
static std::mutex g_mu;
static bool g_has_publish_room_grid = false;
static GridContext3D g_publish_room_grid(0, 1, 0, 1, 0, 1, 10.0f);
static std::vector<float> g_frame_led_xyz;
static std::uint64_t g_frame_led_revision = 0; /* bumped when the LED positions are replaced */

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

#ifdef _WIN32
static bool WriteConfigFile(const RoomSampleFrameProtocol::ConfigHeader& hdr,
                            const std::vector<std::uint32_t>& important_cells)
{
    const std::wstring path = RoomSampleShmPaths::ConfigFilePathW();
    const std::wstring dir = RoomSampleShmPaths::BaseDirW();
    CreateDirectoryW(dir.c_str(), nullptr);

    HANDLE file = CreateFileW(path.c_str(),
                              GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr,
                              CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if(file == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    DWORD written = 0;
    BOOL ok = WriteFile(file, &hdr, (DWORD)sizeof(hdr), &written, nullptr);
    if(!ok || written != sizeof(hdr))
    {
        CloseHandle(file);
        return false;
    }

    if(!important_cells.empty())
    {
        const DWORD payload_bytes = (DWORD)(important_cells.size() * sizeof(std::uint32_t));
        written = 0;
        ok = WriteFile(file, important_cells.data(), payload_bytes, &written, nullptr);
        if(!ok || written != payload_bytes)
        {
            CloseHandle(file);
            return false;
        }
    }

    CloseHandle(file);
    return true;
}
#else
/* Written to a temporary file and renamed over the old one, so the mod never reads half a file. */
static bool WriteConfigFile(const RoomSampleFrameProtocol::ConfigHeader& hdr,
                            const std::vector<std::uint32_t>& important_cells)
{
    if(!RoomSampleShmPaths::EnsureBaseDir())
    {
        return false;
    }
    const std::string path = RoomSampleShmPaths::ConfigFilePath();
    const std::string temp = path + ".tmp";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
        if(!important_cells.empty())
        {
            file.write(reinterpret_cast<const char*>(important_cells.data()),
                       (std::streamsize)(important_cells.size() * sizeof(std::uint32_t)));
        }
        if(!file.flush())
        {
            std::remove(temp.c_str());
            return false;
        }
    }
    return std::rename(temp.c_str(), path.c_str()) == 0;
}
#endif

static std::uint32_t HashConfig(const RoomSampleFrameProtocol::ConfigHeader& h,
                                const std::vector<std::uint32_t>& important_cells)
{
    std::uint32_t hash = 2166136261u;
    const auto* bytes = reinterpret_cast<const unsigned char*>(&h);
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

void PublishIfNeeded(const GridContext3D& grid,
                     const MinecraftGame::Settings& settings,
                     float effect_origin_x,
                     float effect_origin_y,
                     float effect_origin_z,
                     float room_to_world_scale)
{
    static std::uint32_t last_hash = 0;
    static unsigned long long last_write_ms = 0;
    static std::uint64_t last_input_key = 0;
    static bool have_written = false;
    static RoomSampleFrameProtocol::ConfigHeader written_hdr{};
    static std::vector<std::uint32_t> written_cells;
    const unsigned long long now = NowMs();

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
    | LED and mapping it to the cubemap) and only re-send   |
    | the last one every 2 s, so a restarted mod still      |
    | picks it up.                                          |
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
                            facing_pick ? 1 : 0};
        mix(&led_revision, sizeof(led_revision));
        mix(in_f, sizeof(in_f));
        mix(in_i, sizeof(in_i));
        if(have_written && k == last_input_key)
        {
            if(now - last_write_ms >= 2000ULL)
            {
                written_hdr.sequence = 1;
                if(WriteConfigFile(written_hdr, written_cells))
                {
                    written_hdr.sequence = 2;
                    WriteConfigFile(written_hdr, written_cells);
                    last_write_ms = now;
                }
            }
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
    if(!important_cells.empty())
    {
        hdr.flags |= RoomSampleFrameProtocol::kFlagImportantCells;
        const std::uint32_t count = (std::uint32_t)important_cells.size();
        std::memcpy(hdr.reserved + RoomSampleFrameProtocol::kReservedImportantCountOffset,
                    &count,
                    sizeof(count));
    }

    const std::uint32_t hash = HashConfig(hdr, important_cells);
    const unsigned long long refresh_ms = important_cells.empty() ? 1000ULL : 250ULL;
    if(hash == last_hash && now - last_write_ms < refresh_ms)
    {
        if(have_written)
        {
            last_input_key = input_key; /* new inputs, same config as already written */
        }
        return;
    }

    const bool config_changed = hash != last_hash;

    hdr.config_id = hash;
    hdr.sequence = 1;
    if(!WriteConfigFile(hdr, important_cells))
    {
        return;
    }
    hdr.sequence = 2;
    WriteConfigFile(hdr, important_cells);
    written_hdr = hdr;
    written_cells = important_cells;
    have_written = true;
    last_input_key = input_key;

    std::size_t mapped_texels = 0;
    {
        /* Read from the poll / UDP threads and the status card too. */
        std::lock_guard<std::mutex> lock(g_mu);
        g_last_config = hdr;
        g_has_last_config = true;
        mapped_texels = important_cells.size();
    }

    if(config_changed)
    {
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
    }

    last_hash = hash;
    last_write_ms = now;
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
