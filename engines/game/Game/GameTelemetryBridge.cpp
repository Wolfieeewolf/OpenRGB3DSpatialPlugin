// SPDX-License-Identifier: GPL-2.0-or-later

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "GameTelemetryBridge.h"
#include "RoomSampleFrameShmReader.h"
#include "RoomSampleConfigPublisher.h"
#include "RoomSampleFrameProtocol.h"
#include "PluginLog.h"
#include <vector>
#include <chrono>
#include <algorithm>
#include <climits>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
typedef int socklen_t;
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <errno.h>
#endif

namespace
{
static const unsigned short kGameUdpPort = 9876;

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
        telemetry.player_blocks_per_m = (std::max)(0.05f, msg["blocks_per_m"].get<float>());
        telemetry.has_player_blocks_per_m = true;
    }
}

static void ApplyHealthStateEvent(GameTelemetryBridge::TelemetrySnapshot& telemetry, const nlohmann::json& msg)
{
    telemetry.has_health_state = true;
    telemetry.health = msg.value("health", 100.0f);
    telemetry.health_max = (std::max)(1.0f, msg.value("health_max", 100.0f));
    const float hp_per_heart = (std::max)(0.01f, msg.value("hp_per_heart", 2.0f));
    if(msg.contains("hearts") && msg["hearts"].is_number() && msg.contains("hearts_max") && msg["hearts_max"].is_number())
    {
        telemetry.hearts = msg.value("hearts", 0.0f);
        telemetry.hearts_max = (std::max)(1e-3f, msg.value("hearts_max", 1.0f));
    }
    else
    {
        telemetry.hearts = telemetry.health / hp_per_heart;
        telemetry.hearts_max = (std::max)(1e-3f, telemetry.health_max / hp_per_heart);
    }
    telemetry.hunger = msg.value("hunger", 20.0f);
    telemetry.hunger_max = (std::max)(1.0f, msg.value("hunger_max", 20.0f));
    telemetry.air = msg.value("air", 300.0f);
    telemetry.air_max = (std::max)(1.0f, msg.value("air_max", 300.0f));
    telemetry.has_item_durability = msg.value("item_durability_valid", false);
    telemetry.item_durability = msg.value("item_durability", 0.0f);
    telemetry.item_durability_max = (std::max)(1.0f, msg.value("item_durability_max", 1.0f));
}


static void CloseSocketFd(int& fd)
{
    if(fd < 0)
    {
        return;
    }
#ifdef _WIN32
    closesocket((SOCKET)fd);
#else
    close(fd);
#endif
    fd = -1;
}
}

std::mutex GameTelemetryBridge::stats_mutex;
GameTelemetryBridge::Stats GameTelemetryBridge::stats;
GameTelemetryBridge::TelemetrySnapshot GameTelemetryBridge::telemetry;

static RoomSampleFrameShmReader g_room_sample_shm_reader;
static GameTelemetryBridge* g_bridge_instance = nullptr;
static bool g_bridge_wanted = false;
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

GameTelemetryBridge::GameTelemetryBridge()
{
    udp_running = false;
    udp_socket_fd = -1;
}

GameTelemetryBridge::~GameTelemetryBridge()
{
    StopUdpListener();
}

bool GameTelemetryBridge::Register(OpenRGBPluginAPIInterface* rm)
{
    (void)rm;
    g_bridge_instance = this;
    if(g_bridge_wanted)
    {
        StartUdpListener();
        g_room_sample_shm_reader.Start();
    }
    return true;
}

void GameTelemetryBridge::Unregister(OpenRGBPluginAPIInterface* rm)
{
    (void)rm;
    g_room_sample_shm_reader.Stop();
    StopUdpListener();
    if(g_bridge_instance == this)
    {
        g_bridge_instance = nullptr;
    }
}

void GameTelemetryBridge::SetWanted(bool wanted)
{
    if(wanted == g_bridge_wanted)
    {
        return;
    }
    g_bridge_wanted = wanted;
    if(!g_bridge_instance)
    {
        return;
    }
    if(wanted)
    {
        g_bridge_instance->StartUdpListener();
        g_room_sample_shm_reader.Start();
    }
    else
    {
        g_room_sample_shm_reader.Stop();
        g_bridge_instance->StopUdpListener();
    }
}

void GameTelemetryBridge::StartUdpListener()
{
    if(udp_running)
    {
        return;
    }

#ifdef _WIN32
    WSADATA wsa_data;
    if(WSAStartup(MAKEWORD(2, 2), &wsa_data) != 0)
    {
        LOG_ERROR("[3DSpatial] game telemetry UDP: WinSock init failed");
        return;
    }
#endif

    int fd = (int)socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if(fd < 0)
    {
#ifdef _WIN32
        LOG_ERROR("[3DSpatial] game telemetry UDP: socket() failed (WSA error %d)", (int)WSAGetLastError());
        WSACleanup();
#else
        LOG_ERROR("[3DSpatial] game telemetry UDP: socket() failed (errno %d)", errno);
#endif
        return;
    }

    int reuse = 1;
    if(setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char*)&reuse, (socklen_t)sizeof(reuse)) != 0)
    {
        LOG_ERROR("[3DSpatial] game telemetry UDP: setsockopt(SO_REUSEADDR) failed");
    }

    /* Wake regularly so the listener can stop: on Linux, closing a socket does not unblock a
       recvfrom in another thread, and the join on unload would hang OpenRGB. */
#ifdef _WIN32
    const DWORD recv_timeout = 250;
#else
    timeval recv_timeout{};
    recv_timeout.tv_usec = 250 * 1000;
#endif
    if(setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, (const char*)&recv_timeout, (socklen_t)sizeof(recv_timeout)) != 0)
    {
        LOG_ERROR("[3DSpatial] game telemetry UDP: setsockopt(SO_RCVTIMEO) failed");
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kGameUdpPort);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if(bind(fd,
            reinterpret_cast<sockaddr*>(&addr),
            static_cast<socklen_t>(sizeof(addr))) != 0)
    {
#ifdef _WIN32
        LOG_ERROR("[3DSpatial] game telemetry UDP: bind failed on 127.0.0.1:%u (WSA error %d, port busy or blocked?)",
                  (unsigned int)kGameUdpPort,
                  (int)WSAGetLastError());
        WSACleanup();
#else
        LOG_ERROR("[3DSpatial] game telemetry UDP: bind failed on 127.0.0.1:%u (errno %d, port busy?)",
                  (unsigned int)kGameUdpPort,
                  errno);
#endif
        CloseSocketFd(fd);
        return;
    }

    udp_socket_fd = fd;
    udp_running = true;
    udp_thread = std::thread(&GameTelemetryBridge::UdpListenLoop, this);
    LOG_INFO("[3DSpatial] game telemetry UDP listening on 127.0.0.1:%u", (unsigned int)kGameUdpPort);
}

void GameTelemetryBridge::StopUdpListener()
{
    if(!udp_running)
    {
        return;
    }

    udp_running = false;

    /* Close after the join (the listener wakes every 250 ms): closing first lets another
       thread reuse the descriptor. */
    if(udp_thread.joinable())
    {
        udp_thread.join();
    }
    CloseSocketFd(udp_socket_fd);

#ifdef _WIN32
    WSACleanup();
#endif
}

void GameTelemetryBridge::UdpListenLoop()
{
    std::vector<char> buf(65507);
    while(udp_running)
    {
        if(udp_socket_fd < 0)
        {
            break;
        }

        sockaddr_in src_addr;
        socklen_t src_len = (socklen_t)sizeof(src_addr);
        int n = static_cast<int>(
            recvfrom(udp_socket_fd,
                     buf.data(),
                     static_cast<int>(buf.size()),
                     0,
                     reinterpret_cast<sockaddr*>(&src_addr),
                     &src_len));
        if(n <= 0)
        {
            if(!udp_running)
            {
                break;
            }
            continue;
        }

        std::string source;
        std::string type;
        bool valid = ProcessIncomingJson(buf.data(), (size_t)n, source, type);

        std::lock_guard<std::mutex> guard(stats_mutex);
        stats.packets_total++;
        if(valid)
        {
            stats.packets_valid++;
            stats.last_source = source;
            stats.last_type = type;
        }
        else
        {
            stats.packets_error++;
        }
    }
}

bool GameTelemetryBridge::ProcessIncomingJson(const char* data, size_t size, std::string& out_source, std::string& out_type)
{
    if(data == nullptr || size == 0)
    {
        return false;
    }

    try
    {
        nlohmann::json msg = nlohmann::json::parse(data, data + size);
        if(msg.is_object() &&
           msg.contains("version") && msg["version"].is_number() &&
           msg.contains("type") && msg["type"].is_string() &&
           msg.contains("timestamp_ms") && msg["timestamp_ms"].is_number() &&
           msg.contains("source") && msg["source"].is_string())
        {
            int version = msg["version"].get<int>();
            if(version == 1)
            {
                out_type = msg["type"].get<std::string>();
                out_source = msg["source"].get<std::string>();

                bool apply_room_sample_shm = false;

                {
                std::lock_guard<std::mutex> guard(stats_mutex);
                telemetry.last_source = out_source;
                telemetry.last_type = out_type;
                telemetry.last_event_ms = NowMs();
                if(out_type == "player_pose")
                {
                    ApplyPlayerPoseEvent(telemetry, msg);
                }
                else if(out_type == "damage_event")
                {
                    telemetry.has_damage_event = true;
                    telemetry.damage_amount = msg.value("amount", 10.0f);
                    telemetry.damage_dir_x = msg.value("dir_x", 0.0f);
                    telemetry.damage_dir_y = msg.value("dir_y", 0.0f);
                    telemetry.damage_dir_z = msg.value("dir_z", 0.0f);
                    telemetry.damage_received_ms = NowMs();
                }
                else if(out_type == "health_state")
                {
                    ApplyHealthStateEvent(telemetry, msg);
                }
                else if(out_type == "room_sample_shm_notify")
                {
                    apply_room_sample_shm = true;
                }
                }

                if(apply_room_sample_shm)
                {
                    RoomSampleFrameShmReader::TryApplyLatest();
                }
                return true;
            }
        }
    }
    catch(const std::exception& ex)
    {
        static unsigned long long last_parse_log_ms = 0;
        const unsigned long long now = NowMs();
        if(now - last_parse_log_ms > 4000ULL)
        {
            last_parse_log_ms = now;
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

void GameTelemetryBridge::ApplyRoomSampleShmFrame(const RoomSampleFrameProtocol::FrameHeader& hdr,
                                                  std::vector<std::uint32_t> flats,
                                                  std::vector<unsigned char> rgba)
{
    RoomSampleFrameProtocol::ConfigHeader cfg{};
    if(!RoomSampleConfigPublisher::GetLastPublishedConfig(cfg))
    {
        return;
    }
    // Accept frames while the mod catches up after a settings change.
    // Only reject when the cubemap dimensions disagree — config_id churn used to black out LEDs.
    if(hdr.size_x != cfg.size_x || hdr.size_y != cfg.size_y || hdr.size_z != cfg.size_z)
    {
        return;
    }
    std::size_t expect_bytes = 0;
    if(!RoomSampleFrameProtocol::TryComputeRgbaBytes(hdr.size_x, hdr.size_y, hdr.size_z, expect_bytes)
       || rgba.size() != flats.size() * 4u)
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
        /* Live stats the mod puts in reserved[0..11] (older mods: zeros). */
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
    telemetry.room_sample.heading_offset_deg = std::isfinite(cfg.heading_offset_deg) ? cfg.heading_offset_deg : 0.0f;
    telemetry.room_sample.texel_flats = std::make_shared<const std::vector<std::uint32_t>>(std::move(flats));
    telemetry.room_sample.rgba = std::make_shared<const std::vector<unsigned char>>(std::move(rgba));
}

void GameTelemetryBridge::GetStats(unsigned int& packets_total,
                             unsigned int& packets_valid,
                             unsigned int& packets_error,
                             std::string& last_source,
                             std::string& last_type)
{
    std::lock_guard<std::mutex> guard(stats_mutex);
    packets_total = stats.packets_total;
    packets_valid = stats.packets_valid;
    packets_error = stats.packets_error;
    last_source = stats.last_source;
    last_type = stats.last_type;
}

