// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef GAMELIGHTINGBRIDGE_H
#define GAMELIGHTINGBRIDGE_H

#include "GameLightingFormat.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

/** Game-wrapper GW01 frames from OpenRGB's SDK server (GameWrapperSdk), kept for the effects and the UI.
 *  Safe from any thread. */
namespace GameLightingBridge
{

struct DeviceSample
{
    bool active = false;
    bool has_grid = false;
    float r = 0.0f; /**< average of the lit cells */
    float g = 0.0f;
    float b = 0.0f;
    std::uint8_t grid_rows = 0;
    std::uint8_t grid_cols = 0;
    /** Row-major RGB888, grid_rows*grid_cols*3 bytes in use. */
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
    unsigned long long winner_since_ms = 0; /**< the cue is sent again and again; this is when it began */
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
    bool has_devices = false;
    std::uint32_t sequence = 0;
    std::uint64_t timestamp_ms = 0;
    unsigned long long received_ms = 0;
    std::array<DeviceSample, GameLightingFormat::kDeviceCount> devices{};
    std::string source;
    /** amBX sideband (FrameType::AmbxAux): fan / rumble / speed 0..1 for the 9 compass cells. */
    bool has_ambx_aux = false;
    std::array<float, 9> ambx_fan{};
    std::array<float, 9> ambx_rumble{};
    std::array<float, 9> ambx_rumble_speed{};
    /** AmbxWave::Id per compass cell (0 = none), when the game names them. */
    std::array<std::uint8_t, 9> ambx_rumble_wave{};
    bool has_ambx_waveforms = false;
    SemanticCueSample semantic_cue;

    bool HasContent() const { return has_devices || has_ambx_aux || semantic_cue.present; }
};

struct Stats
{
    unsigned int packets_valid = 0;
    unsigned int packets_error = 0;
    std::string last_source;
};

/** The lighting system a source speaks: chroma, ambx, logitech, lightfx, icue or msi. */
std::string SystemOf(const std::string& source);
/** The game behind a source, whatever its system: "logi:Terraria.exe" -> "terraria". */
std::string GameOf(const std::string& source);

/** The last frames as sent. They stay until the game ends: some games pause for minutes between them. */
LightingSnapshot GetSnapshot();
/** Some games send only a few pictures a second (DOOM: 5): fade between them.
 *  Turns the snapshot into what to show at now_ms (steady clock); false = no fade is running. */
bool BlendFrames(LightingSnapshot& snap, unsigned long long now_ms);
Stats GetStats();
/** Goes up with every change. */
std::uint64_t DataRevision();
/** ~0 when no game is sending. */
unsigned long long SnapshotAgeMs();
bool IsConnected();

/** One GW01 frame. False when it is malformed. */
bool IngestFrame(const char* data, std::size_t size);

/** The game ended: forget its lights. `ended_by` empty = whichever game it is. */
void ClearSnapshot(const std::string& ended_by);

/** The system the user prefers, by GameOf(), for games that speak several (SystemOf() values). */
void SetPreferredSystems(const std::map<std::string, std::string>& by_game);

} // namespace GameLightingBridge

#endif
