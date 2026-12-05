// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GAMETELEMETRYBRIDGE_H
#define GAMETELEMETRYBRIDGE_H

#include <mutex>
#include <string>
#include <vector>
#include <cstdint>

#include "RoomSampleFrameProtocol.h"

#include <memory>

// The Minecraft mod reaches the plugin through OpenRGB's SDK server (plugin-specific packets,
// RoomSampleFrameProtocol::SdkPacket). Telemetry pose contract (JSON type "player_pose"):
//   x,y,z     — player eye position in the game's native GameWorld space (not feet).
//   fx,fy,fz  — unit look / forward vector in the same space.
//   ux,uy,uz  — unit up vector in the same space (omit only if world Y is always up).
// The plugin derives a right-handed PlayerLocal basis (right = forward × up) and never
// assumes game +Z equals room +Z or player forward.

class GameTelemetryBridge
{
public:
    struct RoomSampleFrameChannel
    {
        bool has_frame = false;
        unsigned int frame_id = 0;
        std::uint32_t flags = 0;
        int size_x = 0;
        int size_y = 0;
        int size_z = 0;
        float effect_origin_x = 0.0f;
        float effect_origin_y = 0.0f;
        float effect_origin_z = 0.0f;
        float room_to_world_scale = 0.05f;
        float heading_offset_deg = 0.0f;
        /** LED texels only (a dense 512x512x6 cubemap is 6 MB for a few hundred LEDs): sorted flat
            indices ((ix * size_y + iy) * size_z + face) and their RGBA, 4 bytes each, same order. */
        std::shared_ptr<const std::vector<std::uint32_t>> texel_flats;
        std::shared_ptr<const std::vector<unsigned char>> rgba;
    };

    struct TelemetrySnapshot
    {
        RoomSampleFrameChannel room_sample;

        bool has_player_pose = false;
        float player_blocks_per_m = 1.0f;
        bool has_player_blocks_per_m = false;
        float player_x = 0.0f;
        float player_y = 0.0f;
        float player_z = 0.0f;
        float forward_x = 0.0f;
        float forward_y = 0.0f;
        float forward_z = 1.0f;
        float up_x = 0.0f;
        float up_y = 1.0f;
        float up_z = 0.0f;

        bool has_damage_event = false;
        float damage_amount = 0.0f;
        float damage_dir_x = 0.0f;
        float damage_dir_y = 0.0f;
        float damage_dir_z = 0.0f;
        unsigned long long damage_received_ms = 0;

        bool has_health_state = false;
        float health = 100.0f;
        float health_max = 100.0f;
        float hearts = 10.0f;
        float hearts_max = 10.0f;
        float hunger = 20.0f;
        float hunger_max = 20.0f;
        float air = 300.0f;
        float air_max = 300.0f;
        bool has_item_durability = false;
        float item_durability = 0.0f;
        float item_durability_max = 1.0f;

        std::string last_source;
        std::string last_type;
        unsigned long long last_event_ms = 0;
    };

    /** Take the game's data only while a game effect is in the stack (otherwise the mod's
     *  packets are dropped and it is told Room Ambilight is off, so it draws no pictures). */
    static void SetWanted(bool wanted);

    /** OpenRGB's SDK server hands the mod's plugin-specific packets here (OpenRGB3DSpatialPlugin::
     *  OnSDKCommand, on the server's client threads). Returns a reply allocated with new[] (OpenRGB
     *  sends and frees it) or nullptr for no reply; *size is the reply size. */
    static unsigned char* HandleSdkCommand(unsigned int pkt_id, const unsigned char* data, unsigned int* size);

    static void GetStats(unsigned int& packets_total,
                         unsigned int& packets_valid,
                         unsigned int& packets_error,
                         std::string& last_source,
                         std::string& last_type);
    static TelemetrySnapshot GetTelemetrySnapshot();

    static void ApplyRoomSampleFrame(const RoomSampleFrameProtocol::FrameHeader& hdr,
                                     std::vector<std::uint32_t> flats,
                                     std::vector<unsigned char> rgba);

    /** Live counters for the status panel (rates are worked out from two readings). */
    struct LiveRates
    {
        std::uint64_t room_frames = 0;       /* Room Ambilight frames received from the mod */
        std::uint64_t led_frames = 0;        /* times the effect stack pushed colours to the devices */
        long long room_delay_ms = -1;        /* newest frame: mod sent it -> plugin has it (-1 = unknown) */
        unsigned long long room_last_ms = 0; /* steady clock when the newest frame arrived */
        double led_frame_ms = 0.0;           /* average time one effect-stack update takes */
        /* From the mod, in every frame (0 = not reported): */
        int game_fps = 0;                    /* the game's own frame rate */
        int six_views_per_sec = 0;           /* extra game pictures drawn per second (all six sides) */
        double six_view_ms = 0.0;            /* render-thread time per extra picture */
        int six_read_kbps = 0;               /* pictures copied back from the GPU, KB per second */
    };
    /** Called each time the effect stack has sent colours to the devices (and how long it took). */
    static void NoteLedFrameOutput(double frame_ms = 0.0);
    static LiveRates GetLiveRates();

private:
    static bool ProcessIncomingJson(const char* data, size_t size, std::string& out_source, std::string& out_type);

    struct Stats
    {
        unsigned int packets_total = 0;
        unsigned int packets_valid = 0;
        unsigned int packets_error = 0;
        std::string  last_source;
        std::string  last_type;
    };

    static std::mutex stats_mutex;
    static Stats stats;
    static TelemetrySnapshot telemetry;
};

#endif
