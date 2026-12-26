// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef ROOMSAMPLECONFIGPUBLISHER_H
#define ROOMSAMPLECONFIGPUBLISHER_H

#include "RoomSampleFrameProtocol.h"

#include <cstddef>
#include <cstdint>
#include <vector>

struct GridContext3D;

namespace MinecraftGame
{
struct Settings;
}

namespace RoomSampleConfigPublisher
{

/**
 * Global room grid used for Room Ambilight sizing / LED→cubemap mapping.
 * Must match the lights' world_position (not a zone-local effect grid).
 */
void SetPublishRoomGrid(const GridContext3D& room_grid);

/** xyz triplets in room space for every LED that Room Ambilight should cover this frame. */
void SetFrameLedRoomPositions(const float* xyz_triplets, std::size_t triplet_count);

/** The room grid draws the game now: ask the mod for colours all around, not only where lights are. */
void NoteGridDrawn();

void PublishIfNeeded(const GridContext3D& grid,
                     const MinecraftGame::Settings& settings,
                     float effect_origin_x,
                     float effect_origin_y,
                     float effect_origin_z,
                     float room_to_world_scale);

bool GetLastPublishedConfig(RoomSampleFrameProtocol::ConfigHeader& out);

/** The mod's config request (OpenRGB SDK thread): kSdkConfigOff, kSdkConfigUnchanged, or
    kSdkConfigFollows with the config bytes (ConfigHeader + LED texel indices) in out. */
std::uint32_t GetConfigForMod(std::uint32_t known_config_id, std::vector<unsigned char>& out);

}

#endif
