// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GAMELIGHTINGBRIDGE_H
#define GAMELIGHTINGBRIDGE_H

#include "GameLightingFormat.h"

#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

class OpenRGBPluginAPIInterface;

/** Game-wrapper GW01 ingest via OpenRGB SDK pkt 12 (`GameWrapperSdk`). */
class GameLightingBridge
{
public:
    struct DeviceSample
    {
        bool active = false;
        bool has_grid = false; /**< full Chroma matrix present */
        float r = 0.0f;
        float g = 0.0f;
        float b = 0.0f;
        std::uint8_t grid_rows = 0;
        std::uint8_t grid_cols = 0;
        /** Row-major RGB888, size grid_rows*grid_cols*3 (capped at kMaxGridCells). */
        std::array<std::uint8_t, GameLightingFormat::kMaxGridCells * 3u> grid_rgb{};
        /** What the lights showed when this frame came, in this frame's rows and columns. */
        std::array<std::uint8_t, GameLightingFormat::kMaxGridCells * 3u> from_rgb{};
        unsigned long long received_ms = 0;
        unsigned int blend_ms = 0; /**< fade from from_rgb to grid_rgb over this long; 0 = at once */
    };

    /** Named CgSDK cue (FrameType::SemanticCue). */
    struct SemanticCueSample
    {
        bool present = false;
        bool has_wash = false;
        std::uint8_t winner_kind = 0; /**< GameLightingFormat::SemanticCueKind */
        std::uint8_t winner_priority = 0;
        std::uint8_t wash_r = 0;
        std::uint8_t wash_g = 0;
        std::uint8_t wash_b = 0;
        std::string game;
        std::string winner;
        struct Active
        {
            std::string name;
            std::uint8_t kind = 0;
            std::uint8_t priority = 0;
        };
        std::vector<Active> actives;
    };

    struct LightingSnapshot
    {
        bool has_frame = false;
        bool has_devices = false;
        std::uint32_t sequence = 0;
        std::uint64_t timestamp_ms = 0;
        unsigned long long received_ms = 0;
        float r = 0.0f;
        float g = 0.0f;
        float b = 0.0f;
        std::array<DeviceSample, GameLightingFormat::kDeviceCount> devices{};
        std::string source;
        /** amBX AmbxAux sideband (FrameType=3): 9 compass fan / rumble / speed 0..1. */
        bool has_ambx_aux = false;
        std::array<float, 9> ambx_fan{};
        std::array<float, 9> ambx_rumble{};
        std::array<float, 9> ambx_rumble_speed{};
        /** AmbxWave::Id per compass cell (0 = none); present when wire payload ≥ 36 bytes. */
        std::array<std::uint8_t, 9> ambx_rumble_wave{};
        bool has_ambx_waveforms = false;
        /** iCUE CgSDK named winner + active set (FrameType=4). */
        SemanticCueSample semantic_cue;
    };

    GameLightingBridge();
    ~GameLightingBridge();

    bool Register(OpenRGBPluginAPIInterface* api);
    void Unregister(OpenRGBPluginAPIInterface* api);

    static LightingSnapshot GetSnapshot();
    /** Some games send only a few pictures a second (DOOM: 5): fade between them.
     *  Turns the snapshot into what to show at now_ms (steady clock); false = no fade is running. */
    static bool BlendFrames(LightingSnapshot& snap, unsigned long long now_ms);
    static void GetStats(unsigned int& packets_total,
                         unsigned int& packets_valid,
                         unsigned int& packets_error,
                         std::string& last_source);
    static std::uint64_t DataRevision();
    static unsigned long long SnapshotAgeMs();
    static bool IsConnected(unsigned long long stale_ms = 5000);

    /** Ingest one GW01 datagram (OpenRGB SDK push). Bumps DataRevision on success. */
    static bool IngestFrame(const char* data, std::size_t size);

    /** Drop all device / aux state (game exit / session_watch). Bumps DataRevision. */
    static void ClearSnapshot(const char* ended_by = nullptr);

    /**
     * Per-game preferred lighting system (from Game wrapper capture settings).
     * Keys: bare game id (no vendor prefix). Values: auto|chroma|ambx|logitech|lightfx|icue|msi.
     */
    static void SetPreferredSystems(const std::map<std::string, std::string>& by_game_key);

private:
    /** @p out_superseded is set when a valid frame was dropped because another source owns the room. */
    static bool ProcessIncomingFrame(const char* data,
                                     std::size_t size,
                                     std::string& out_source,
                                     bool& out_superseded);

    struct Stats
    {
        unsigned int packets_total = 0;
        unsigned int packets_valid = 0;
        unsigned int packets_error = 0;
        std::string last_source;
    };

    static std::mutex stats_mutex;
    static Stats stats;
    static LightingSnapshot snapshot;
    static std::map<std::string, std::string> preferred_systems_;
};

#endif
