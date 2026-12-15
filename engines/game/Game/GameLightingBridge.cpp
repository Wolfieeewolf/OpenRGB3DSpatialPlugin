// SPDX-License-Identifier: GPL-2.0-only

#include "GameLightingBridge.h"
#include "GameLightingFormat.h"

#include <atomic>
#include <chrono>
#include <cstring>

namespace
{
std::atomic<std::uint64_t> g_lighting_data_revision{0};

static unsigned long long NowMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
} // namespace

std::mutex GameLightingBridge::stats_mutex;
GameLightingBridge::Stats GameLightingBridge::stats;
GameLightingBridge::LightingSnapshot GameLightingBridge::snapshot;

GameLightingBridge::GameLightingBridge() = default;

GameLightingBridge::~GameLightingBridge() = default;

bool GameLightingBridge::Register(OpenRGBPluginAPIInterface* api)
{
    (void)api;
    return true;
}

void GameLightingBridge::Unregister(OpenRGBPluginAPIInterface* api)
{
    (void)api;
}

bool GameLightingBridge::IngestFrame(const char* data, std::size_t size)
{
    std::string source;
    if(!ProcessIncomingFrame(data, size, source))
        return false;
    g_lighting_data_revision.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool GameLightingBridge::ProcessIncomingFrame(const char* data, std::size_t size, std::string& out_source)
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    stats.packets_total++;

    if(!GameLightingFormat::IsMagic(data, size) || size < GameLightingFormat::kDeviceGridHeaderSize)
    {
        stats.packets_error++;
        return false;
    }

    const auto frame_type = static_cast<GameLightingFormat::FrameType>(static_cast<std::uint8_t>(data[16]));

    char src_buf[25]{};
    std::memcpy(src_buf, data + 17, 24);
    src_buf[24] = '\0';
    out_source = src_buf;

    GameLightingFormat::DeviceGridHeader hdr{};
    std::memcpy(&hdr, data, sizeof(hdr));

    /* New wrapper source — drop other games' device slots (Cat Quest matrices
     * were sticking around under source=amBX and washing the room). */
    if(!out_source.empty() && out_source != snapshot.source)
    {
        for(std::uint8_t i = 0; i < GameLightingFormat::kDeviceCount; ++i)
            snapshot.devices[i] = DeviceSample{};
        snapshot.has_ambx_aux = false;
        snapshot.has_ambx_waveforms = false;
        snapshot.has_devices = false;
        snapshot.has_frame = false;
    }

    if(frame_type == GameLightingFormat::FrameType::AmbxAux)
    {
        if(hdr.rows != 1 || hdr.cols != 9)
        {
            stats.packets_error++;
            return false;
        }
        const std::size_t need = GameLightingFormat::kDeviceGridHeaderSize + 9u * 3u;
        if(size < need)
        {
            stats.packets_error++;
            return false;
        }
        const auto* rgb = reinterpret_cast<const std::uint8_t*>(data + GameLightingFormat::kDeviceGridHeaderSize);
        for(int i = 0; i < 9; ++i)
        {
            snapshot.ambx_fan[(size_t)i] = rgb[i * 3 + 0] / 255.f;
            snapshot.ambx_rumble[(size_t)i] = rgb[i * 3 + 1] / 255.f;
            snapshot.ambx_rumble_speed[(size_t)i] = rgb[i * 3 + 2] / 255.f;
            snapshot.ambx_rumble_wave[(size_t)i] = 0;
        }
        snapshot.has_ambx_aux = true;
        snapshot.has_ambx_waveforms = false;
        const std::size_t with_waves = need + 9u;
        if(size >= with_waves)
        {
            const auto* waves = rgb + 9 * 3;
            for(int i = 0; i < 9; ++i)
                snapshot.ambx_rumble_wave[(size_t)i] = waves[i];
            snapshot.has_ambx_waveforms = true;
        }
        snapshot.received_ms = NowMs();
        if(!out_source.empty())
            snapshot.source = out_source;
        stats.packets_valid++;
        stats.last_source = out_source.empty() ? snapshot.source : out_source;
        return true;
    }

    if(frame_type != GameLightingFormat::FrameType::DeviceGrid)
    {
        stats.packets_error++;
        return false;
    }

    if(hdr.device_id >= GameLightingFormat::kDeviceCount || hdr.rows == 0 || hdr.cols == 0)
    {
        stats.packets_error++;
        return false;
    }
    if(hdr.rows > GameLightingFormat::kMaxGridRows || hdr.cols > GameLightingFormat::kMaxGridCols)
    {
        stats.packets_error++;
        return false;
    }

    const std::size_t cells = (std::size_t)hdr.rows * (std::size_t)hdr.cols;
    const std::size_t need = GameLightingFormat::kDeviceGridHeaderSize + cells * 3u;
    if(size < need || cells > GameLightingFormat::kMaxGridCells)
    {
        stats.packets_error++;
        return false;
    }

    DeviceSample& out = snapshot.devices[hdr.device_id];
    out.active = (hdr.flags & GameLightingFormat::kDeviceGridFlagActive) != 0;
    out.has_grid = out.active;
    out.grid_rows = hdr.rows;
    out.grid_cols = hdr.cols;
    out.grid_rgb.fill(0);
    std::memcpy(out.grid_rgb.data(), data + GameLightingFormat::kDeviceGridHeaderSize, cells * 3u);

    double ar = 0.0, ag = 0.0, ab = 0.0;
    int an = 0;
    for(std::size_t i = 0; i < cells; ++i)
    {
        const std::uint8_t r = out.grid_rgb[i * 3u + 0];
        const std::uint8_t g = out.grid_rgb[i * 3u + 1];
        const std::uint8_t b = out.grid_rgb[i * 3u + 2];
        if(r == 0 && g == 0 && b == 0)
            continue;
        ar += r;
        ag += g;
        ab += b;
        ++an;
    }
    if(an > 0)
    {
        out.r = (float)(ar / (255.0 * (double)an));
        out.g = (float)(ag / (255.0 * (double)an));
        out.b = (float)(ab / (255.0 * (double)an));
    }
    else
    {
        out.r = out.g = out.b = 0.0f;
    }

    snapshot.has_frame = true;
    snapshot.has_devices = true;
    snapshot.sequence = hdr.sequence;
    snapshot.timestamp_ms = hdr.timestamp_ms;
    snapshot.received_ms = NowMs();
    snapshot.source = out_source;
    snapshot.r = out.r;
    snapshot.g = out.g;
    snapshot.b = out.b;

    stats.packets_valid++;
    stats.last_source = out_source;
    return true;
}

GameLightingBridge::LightingSnapshot GameLightingBridge::GetSnapshot()
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    /* Return the last ingest as-is. Chroma titles often pause seconds/minutes
     * between SetEffect calls; blanking here made the room go black while the
     * UI still looked "live". Game exit clears via ClearSnapshot (pkt 13). */
    return snapshot;
}

std::uint64_t GameLightingBridge::DataRevision()
{
    return g_lighting_data_revision.load(std::memory_order_relaxed);
}

void GameLightingBridge::GetStats(unsigned int& packets_total,
                                  unsigned int& packets_valid,
                                  unsigned int& packets_error,
                                  std::string& last_source)
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    packets_total = stats.packets_total;
    packets_valid = stats.packets_valid;
    packets_error = stats.packets_error;
    last_source = stats.last_source;
}

unsigned long long GameLightingBridge::SnapshotAgeMs()
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    if(snapshot.received_ms == 0 || (!snapshot.has_frame && !snapshot.has_ambx_aux && !snapshot.has_devices))
        return ~0ull;
    const unsigned long long now = NowMs();
    if(now < snapshot.received_ms)
        return 0;
    return now - snapshot.received_ms;
}

bool GameLightingBridge::IsConnected(unsigned long long stale_ms)
{
    const unsigned long long age = SnapshotAgeMs();
    return age != ~0ull && age <= stale_ms;
}

void GameLightingBridge::ClearSnapshot(const char* ended_by)
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    snapshot = LightingSnapshot{};
    /* Do not stuff "exe:end" into last_source — the capture UI treats that as a
     * live game key (and the 24-char wire name already truncates Shipping). */
    (void)ended_by;
    stats.last_source.clear();
    g_lighting_data_revision.fetch_add(1, std::memory_order_relaxed);
}
