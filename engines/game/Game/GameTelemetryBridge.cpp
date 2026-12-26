// SPDX-License-Identifier: GPL-2.0-or-later

#include "GameTelemetryBridge.h"
#include "RoomSampleFrameDecoder.h"
#include "RoomSampleConfigPublisher.h"
#include "RoomSampleFrameProtocol.h"
#include "PluginLog.h"
#include <vector>
#include <chrono>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>

static unsigned long long NowMs()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

static float LerpFloat(float a, float b, float t)
{
    return a + (b - a) * t;
}

static void ApplyPlayerPoseEvent(GameTelemetryBridge::TelemetrySnapshot& telemetry, const nlohmann::json& msg)
{
    if(msg.contains("x") && msg.contains("y") && msg.contains("z") &&
       msg.contains("fx") && msg.contains("fy") && msg.contains("fz") &&
       msg.contains("ux") && msg.contains("uy") && msg.contains("uz"))
    {
        float nx = msg["x"].get<float>();
        float ny = msg["y"].get<float>();
        float nz = msg["z"].get<float>();
        float nfx = msg["fx"].get<float>();
        float nfy = msg["fy"].get<float>();
        float nfz = msg["fz"].get<float>();
        float nux = msg["ux"].get<float>();
        float nuy = msg["uy"].get<float>();
        float nuz = msg["uz"].get<float>();
        if(!telemetry.has_player_pose)
        {
            telemetry.player_x = nx;
            telemetry.player_y = ny;
            telemetry.player_z = nz;
            telemetry.forward_x = nfx;
            telemetry.forward_y = nfy;
            telemetry.forward_z = nfz;
            telemetry.up_x = nux;
            telemetry.up_y = nuy;
            telemetry.up_z = nuz;
        }
        else
        {
            const float alpha = 0.35f;
            telemetry.player_x = LerpFloat(telemetry.player_x, nx, alpha);
            telemetry.player_y = LerpFloat(telemetry.player_y, ny, alpha);
            telemetry.player_z = LerpFloat(telemetry.player_z, nz, alpha);
            telemetry.forward_x = LerpFloat(telemetry.forward_x, nfx, alpha);
            telemetry.forward_y = LerpFloat(telemetry.forward_y, nfy, alpha);
            telemetry.forward_z = LerpFloat(telemetry.forward_z, nfz, alpha);
            telemetry.up_x = LerpFloat(telemetry.up_x, nux, alpha);
            telemetry.up_y = LerpFloat(telemetry.up_y, nuy, alpha);
            telemetry.up_z = LerpFloat(telemetry.up_z, nuz, alpha);
        }
        telemetry.has_player_pose = true;
    }
    if(msg.contains("blocks_per_m") && msg["blocks_per_m"].is_number())
    {
        telemetry.player_blocks_per_m = std::max(0.05f, msg["blocks_per_m"].get<float>());
        telemetry.has_player_blocks_per_m = true;
    }
}

static void ApplyHealthStateEvent(GameTelemetryBridge::TelemetrySnapshot& telemetry, const nlohmann::json& msg)
{
    telemetry.has_health_state = true;
    telemetry.health = msg.value("health", 100.0f);
    telemetry.health_max = std::max(1.0f, msg.value("health_max", 100.0f));
    telemetry.hearts = msg.value("hearts", 10.0f);
    telemetry.hearts_max = std::max(1e-3f, msg.value("hearts_max", 10.0f));
    telemetry.hunger = msg.value("hunger", 20.0f);
    telemetry.hunger_max = std::max(1.0f, msg.value("hunger_max", 20.0f));
    telemetry.air = msg.value("air", 300.0f);
    telemetry.air_max = std::max(1.0f, msg.value("air_max", 300.0f));
    telemetry.has_item_durability = msg.value("item_durability_valid", false);
    telemetry.item_durability = msg.value("item_durability", 0.0f);
    telemetry.item_durability_max = std::max(1.0f, msg.value("item_durability_max", 1.0f));
}

std::mutex GameTelemetryBridge::stats_mutex;
GameTelemetryBridge::Stats GameTelemetryBridge::stats;
GameTelemetryBridge::TelemetrySnapshot GameTelemetryBridge::telemetry;

static std::atomic<bool> g_bridge_wanted{false};
static std::atomic<std::uint64_t> g_room_frames{0};
static std::atomic<std::uint64_t> g_led_frames{0};
static std::atomic<long long> g_room_delay_ms{-1};
static std::atomic<unsigned long long> g_room_last_ms{0};
static std::atomic<double> g_led_frame_ms{0.0};
static std::atomic<int> g_game_fps{0};
static std::atomic<int> g_six_views_ps{0};
static std::atomic<int> g_six_view_ms_x100{0};
static std::atomic<int> g_six_read_kbps{0};

void GameTelemetryBridge::NoteLedFrameOutput(double frame_ms)
{
    g_led_frames.fetch_add(1, std::memory_order_relaxed);
    if(frame_ms > 0.0)
    {
        /* Smoothed: about the last 20 updates. */
        const double prev = g_led_frame_ms.load(std::memory_order_relaxed);
        g_led_frame_ms.store(prev <= 0.0 ? frame_ms : prev * 0.95 + frame_ms * 0.05, std::memory_order_relaxed);
    }
}

GameTelemetryBridge::LiveRates GameTelemetryBridge::GetLiveRates()
{
    LiveRates r;
    r.room_frames = g_room_frames.load(std::memory_order_relaxed);
    r.led_frames = g_led_frames.load(std::memory_order_relaxed);
    r.room_delay_ms = g_room_delay_ms.load(std::memory_order_relaxed);
    r.room_last_ms = g_room_last_ms.load(std::memory_order_relaxed);
    r.led_frame_ms = g_led_frame_ms.load(std::memory_order_relaxed);
    r.game_fps = g_game_fps.load(std::memory_order_relaxed);
    r.six_views_per_sec = g_six_views_ps.load(std::memory_order_relaxed);
    r.six_view_ms = g_six_view_ms_x100.load(std::memory_order_relaxed) / 100.0;
    r.six_read_kbps = g_six_read_kbps.load(std::memory_order_relaxed);
    return r;
}

void GameTelemetryBridge::SetWanted(bool wanted)
{
    g_bridge_wanted.store(wanted);
}

unsigned char* GameTelemetryBridge::HandleSdkCommand(unsigned int pkt_id, const unsigned char* data, unsigned int* size)
{
    const unsigned int in_size = size ? *size : 0;
    if(size)
    {
        *size = 0;
    }
    const bool wanted = g_bridge_wanted.load();
    switch(pkt_id)
    {
        case RoomSampleFrameProtocol::kSdkTelemetryJson:
        {
            if(!wanted)
            {
                return nullptr;
            }
            const bool valid = ProcessIncomingJson(data, in_size);
            std::lock_guard<std::mutex> guard(stats_mutex);
            (valid ? stats.packets_valid : stats.packets_error)++;
            return nullptr;
        }
        case RoomSampleFrameProtocol::kSdkRoomFrame:
            if(wanted)
            {
                RoomSampleFrameDecoder::Apply(data, in_size);
            }
            return nullptr;
        case RoomSampleFrameProtocol::kSdkGetRoomConfig:
        {
            /* Request: uint32 config id the mod has (0 = none). Reply: uint32 status, then the
               config (ConfigHeader + LED texel indices) when it changed. */
            std::uint32_t known_id = 0;
            if(data && in_size >= sizeof(known_id))
            {
                std::memcpy(&known_id, data, sizeof(known_id));
            }
            std::vector<unsigned char> config;
            std::uint32_t status = RoomSampleFrameProtocol::kSdkConfigOff;
            if(wanted)
            {
                status = RoomSampleConfigPublisher::GetConfigForMod(known_id, config);
            }
            unsigned char* reply = new unsigned char[sizeof(status) + config.size()];
            std::memcpy(reply, &status, sizeof(status));
            if(!config.empty())
            {
                std::memcpy(reply + sizeof(status), config.data(), config.size());
            }
            if(size)
            {
                *size = (unsigned int)(sizeof(status) + config.size());
            }
            return reply;
        }
        default:
            return nullptr;
    }
}

bool GameTelemetryBridge::ProcessIncomingJson(const unsigned char* data, size_t size)
{
    try
    {
        const nlohmann::json msg = nlohmann::json::parse(data, data + size);
        if(msg.at("version").get<int>() != 1)
        {
            return false;
        }
        const std::string type = msg.at("type").get<std::string>();
        std::lock_guard<std::mutex> guard(stats_mutex);
        telemetry.last_event_ms = NowMs();
        if(type == "player_pose")
        {
            ApplyPlayerPoseEvent(telemetry, msg);
        }
        else if(type == "damage_event")
        {
            telemetry.has_damage_event = true;
            telemetry.damage_amount = msg.value("amount", 10.0f);
            telemetry.damage_dir_x = msg.value("dir_x", 0.0f);
            telemetry.damage_dir_y = msg.value("dir_y", 0.0f);
            telemetry.damage_dir_z = msg.value("dir_z", 0.0f);
            telemetry.damage_received_ms = NowMs();
        }
        else if(type == "health_state")
        {
            ApplyHealthStateEvent(telemetry, msg);
        }
        return true;
    }
    catch(const std::exception& ex)
    {
        static std::atomic<unsigned long long> last_log_ms{0};
        const unsigned long long now = NowMs();
        if(now - last_log_ms.exchange(now) > 4000ULL)
        {
            LOG_ERROR("[3DSpatial] game telemetry JSON error: %s (size %zu)", ex.what(), size);
        }
    }

    return false;
}

GameTelemetryBridge::TelemetrySnapshot GameTelemetryBridge::GetTelemetrySnapshot()
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    return telemetry;
}

void GameTelemetryBridge::ApplyRoomSampleFrame(const RoomSampleFrameProtocol::FrameHeader& hdr,
                                               std::vector<std::uint32_t> flats,
                                               std::vector<unsigned char> rgba)
{
    RoomSampleFrameProtocol::ConfigHeader cfg{};
    if(!RoomSampleConfigPublisher::GetLastPublishedConfig(cfg))
    {
        return;
    }
    /* A frame for the previous config is fine while the mod catches up: only the size must agree. */
    if(hdr.size_x != cfg.size_x || hdr.size_y != cfg.size_y || hdr.size_z != cfg.size_z)
    {
        return;
    }

    {
        /* The mod stamps frames with the wall clock (same computer): how long it took to get here. */
        const long long wall_now = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::system_clock::now().time_since_epoch())
                                       .count();
        const long long stamp = (long long)hdr.timestamp_ms;
        g_room_delay_ms.store(stamp > 1000000000000LL && wall_now >= stamp && wall_now - stamp < 60000 ? wall_now - stamp : -1,
                              std::memory_order_relaxed);
        g_room_last_ms.store(NowMs(), std::memory_order_relaxed);
        /* Live stats the mod puts in reserved[0..11]. */
        std::uint16_t s16[4] = {};
        std::uint32_t kbps = 0;
        std::memcpy(s16, hdr.reserved, sizeof(s16));
        std::memcpy(&kbps, hdr.reserved + 8, sizeof(kbps));
        g_game_fps.store(s16[0], std::memory_order_relaxed);
        g_six_views_ps.store(s16[1], std::memory_order_relaxed);
        g_six_view_ms_x100.store(s16[2], std::memory_order_relaxed);
        g_six_read_kbps.store((int)kbps, std::memory_order_relaxed);
        g_room_frames.fetch_add(1, std::memory_order_relaxed);
    }
    std::lock_guard<std::mutex> guard(stats_mutex);
    telemetry.room_sample.has_frame = true;
    telemetry.room_sample.frame_id = hdr.frame_id;
    telemetry.room_sample.flags = cfg.flags;
    telemetry.room_sample.size_x = hdr.size_x;
    telemetry.room_sample.size_y = hdr.size_y;
    telemetry.room_sample.size_z = hdr.size_z;
    telemetry.room_sample.effect_origin_x = cfg.effect_origin_x;
    telemetry.room_sample.effect_origin_y = cfg.effect_origin_y;
    telemetry.room_sample.effect_origin_z = cfg.effect_origin_z;
    telemetry.room_sample.room_to_world_scale = cfg.room_to_world_scale;
    telemetry.room_sample.heading_offset_deg = cfg.heading_offset_deg;
    telemetry.room_sample.texel_flats = std::make_shared<const std::vector<std::uint32_t>>(std::move(flats));
    telemetry.room_sample.rgba = std::make_shared<const std::vector<unsigned char>>(std::move(rgba));
}

GameTelemetryBridge::Stats GameTelemetryBridge::GetStats()
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    return stats;
}
