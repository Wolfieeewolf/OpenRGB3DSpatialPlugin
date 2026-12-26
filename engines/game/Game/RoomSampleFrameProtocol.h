// SPDX-License-Identifier: GPL-2.0-or-later
//
// Room Ambilight, as the Minecraft mod speaks it: a cube of six pictures around the player's eye. Each
// LED takes the colour of the texel in its direction from the listening spot.

#ifndef ROOMSAMPLEFRAMEPROTOCOL_H
#define ROOMSAMPLEFRAMEPROTOCOL_H

#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <cmath>

namespace RoomSampleFrameProtocol
{

constexpr std::uint32_t kConfigMagic = 0x52434647u; // 'RCFG'
constexpr std::uint32_t kFrameMagic = 0x5253414Du;   // 'RSAM'
constexpr std::uint16_t kVersion = 1;
constexpr std::uint32_t kConfigHeaderBytes = 128;
constexpr std::uint32_t kFrameHeaderBytes = 64;

/** OpenRGB SDK plugin-specific packet ids (NET_PACKET_ID_PLUGINMANAGER_PLUGIN_SPECIFIC, packet
    device id = this plugin's index in OpenRGB's plugin list). The mod is an OpenRGB SDK client. */
constexpr std::uint32_t kSdkTelemetryJson = 1; /* UTF-8 JSON event (player_pose, health_state, damage_event); no reply */
constexpr std::uint32_t kSdkRoomFrame = 2;     /* FrameHeader + sparse LED texels; no reply */
constexpr std::uint32_t kSdkGetRoomConfig = 3; /* uint32 known config id -> uint32 status [+ config] */
/* 10: Movie Sync request (MovieSync::kSdkRequest in MovieSyncListener.h) */
/* 11: Game-wrapper GW01 snapshot poll (GameWrapperSdkProtocol::kSdkGwGetFrame) */
/* 12: Game-wrapper GW01 frame push   (GameWrapperSdkProtocol::kSdkGwPushFrame) */
/* 13: Game-wrapper end session clear (GameWrapperSdkProtocol::kSdkGwEndSession) */
/** kSdkGetRoomConfig reply status. */
constexpr std::uint32_t kSdkConfigOff = 0;       /* no Room Ambilight layer running: draw no pictures */
constexpr std::uint32_t kSdkConfigUnchanged = 1; /* the mod's config id is current */
constexpr std::uint32_t kSdkConfigFollows = 2;   /* ConfigHeader + important texel indices follow */
/** Flag bits 0, 3, 5 and 6 are unused (reserved). */
constexpr std::uint32_t kFlagEnabled = 1u << 1;
/** Config file has important_cell_count in reserved[0..3] and that many uint32 flat indices after the header. */
constexpr std::uint32_t kFlagImportantCells = 1u << 2;
/**
 * Cubemap frame: size_x == size_y == face resolution, size_z == 6.
 * Face order (iz): +X,-X,+Y,-Y,+Z,-Z in player-local space (right, left, up, down, forward, back).
 * Flat texel: ((u * face_size + v) * 6 + face) * 4  with u,v in [0, face_size).
 * Only LED-covered texels are filled (important indices); the rest stay unused.
 */
constexpr std::uint32_t kFlagCubemap = 1u << 4;
/**
 * Frame payload is sparse LED texels: uint32 count, then count × (uint32 flat, u8 r,g,b,a).
 * Avoids allocating face²×6×4 (breaks ~face 390+ under heap/SHM pressure).
 */
constexpr std::uint32_t kFlagSparseLedTexels = 1u << 7;
/** Max dense cubemap cells after sparse expand (512²×6). */
constexpr std::size_t kMaxCells = 512u * 512u * 6u;
/**
 * Unique LED-mapped cubemap texels published to the mod.
 * Wallpaper Engine display matrices often exceed 16k LEDs; keep headroom for ~256×144 + extras.
 */
constexpr std::uint32_t kMaxImportantCells = 65536u;
/** Max LED room positions retained when building the important set (may exceed unique texels). */
constexpr std::uint32_t kMaxLedPositions = 131072u;
constexpr int kCubemapFaceCount = 6;
/** LED directions are published as texels of a cube this many pixels per side (about 0.18 degree
    steps): the precision of each LED's direction, not a fill cost. */
constexpr int kCubemapFaceSizeMax = 512;
/** reserved[0..3] = important count. reserved[12..23] are unused. */
constexpr std::size_t kReservedImportantCountOffset = 0;
/** uint32: how many of those are lights. The rest are the room grid's (GridTexelFlat). For the status card. */
constexpr std::size_t kReservedLightCountOffset = 4;
/** uint32 option bits (below). */
constexpr std::size_t kReservedOptionsOffset = 8;
/** Option bit: LEDs from six game pictures around the player (cube of 90-degree views). */
constexpr std::uint32_t kOptSixView = 2u;
/** reserved[24..27]: six-view picture size per face, in pixels (uint32). */
constexpr std::size_t kReservedSixViewSizeOffset = 24;
/** reserved[28..31]: six-view read-back size (uint32): pictures are averaged down to this on the GPU. */
constexpr std::size_t kReservedSixViewReadOffset = 28;
#pragma pack(push, 1)
struct ConfigHeader
{
    std::uint32_t magic;
    std::uint16_t version;
    std::uint16_t header_bytes;
    std::uint32_t sequence;
    std::uint32_t config_id;
    std::uint32_t flags;
    std::int32_t size_x;
    std::int32_t size_y;
    std::int32_t size_z;
    float room_min_x;
    float room_min_y;
    float room_min_z;
    float room_max_x;
    float room_max_y;
    float room_max_z;
    float effect_origin_x;
    float effect_origin_y;
    float effect_origin_z;
    float room_to_world_scale;
    /** Room forward turned from the room's -Z toward +X by this many degrees ("Facing": toward a
        display). The plugin rotates the LED directions by it before publishing. */
    float heading_offset_deg;
    float pos_offset_forward_blocks;
    float pos_offset_right_blocks;
    float pos_offset_up_blocks;
    std::uint32_t target_cells;
    std::uint8_t reserved[36];
};

struct FrameHeader
{
    std::uint32_t magic;
    std::uint16_t version;
    std::uint16_t header_bytes;
    std::uint32_t sequence;
    std::uint32_t frame_id;
    std::uint64_t timestamp_ms;
    std::uint32_t config_id;
    std::int32_t size_x;
    std::int32_t size_y;
    std::int32_t size_z;
    std::uint32_t rgba_raw_size;
    std::uint32_t rgba_stored_size;
    std::uint32_t flags;
    /** reserved[0..11]: the mod's live stats: uint16 game fps, uint16 pictures/s, uint16 ms per
        picture x100, uint16 picture size, uint32 read-back KB/s. */
    std::uint8_t reserved[12];
};
#pragma pack(pop)

static_assert(sizeof(ConfigHeader) == kConfigHeaderBytes, "RoomSampleFrameProtocol::ConfigHeader size mismatch");
static_assert(sizeof(FrameHeader) == kFrameHeaderBytes, "RoomSampleFrameProtocol::FrameHeader size mismatch");

inline bool IsCubemapLayout(int sx, int sy, int sz, std::uint32_t flags)
{
    return (flags & kFlagCubemap) != 0 && sx > 0 && sx == sy && sz == kCubemapFaceCount
           && sx <= kCubemapFaceSizeMax;
}

inline bool TryComputeRgbaBytes(int sx, int sy, int sz, std::size_t& out_bytes)
{
    if(sx <= 0 || sy <= 0 || sz <= 0)
    {
        return false;
    }
    const std::size_t ux = (std::size_t)sx;
    const std::size_t uy = (std::size_t)sy;
    const std::size_t uz = (std::size_t)sz;
    if(ux > (SIZE_MAX / uy) || ux * uy > (SIZE_MAX / uz) || ux * uy * uz > (SIZE_MAX / 4u))
    {
        return false;
    }
    out_bytes = ux * uy * uz * 4u;
    return out_bytes / 4u <= kMaxCells;
}

/** The room grid's own cube of directions, asked for next to the lights' while the grid shows. */
constexpr int kGridCubeEdge = 32;
/** Texel (x, y) of a face of that cube, as a flat index of the cube of `face_size` the mod knows. */
inline std::uint32_t GridTexelFlat(int face, int x, int y, int face_size)
{
    const int u = (2 * x + 1) * face_size / (2 * kGridCubeEdge);
    const int v = (2 * y + 1) * face_size / (2 * kGridCubeEdge);
    return (std::uint32_t)((u * face_size + v) * kCubemapFaceCount + face);
}

/** Sparse LED payload: uint32 count + count × (uint32 flat, u8 r,g,b,a). */
inline std::size_t SparseLedPayloadBytes(std::uint32_t count)
{
    return 4u + (std::size_t)count * 8u;
}

/** Room-relative (right, up, forward = toward -Z) -> player-local, with room forward turned
    heading_deg toward +X (right). Rotates in place. */
inline void ApplyHeading(float heading_deg, float& right, float& forward)
{
    if(heading_deg == 0.0f)
    {
        return;
    }
    const float h = heading_deg * 3.14159265358979f / 180.0f;
    const float c = std::cos(h);
    const float s = std::sin(h);
    const float r = right * c - forward * s;
    const float f = right * s + forward * c;
    right = r;
    forward = f;
}

/** Map a unit direction in player-local space to cubemap face + u,v in [0,1]. */
inline void DirectionToCubemapUv(float dx, float dy, float dz, int& face, float& u, float& v)
{
    const float ax = std::fabs(dx);
    const float ay = std::fabs(dy);
    const float az = std::fabs(dz);
    if(ax >= ay && ax >= az)
    {
        if(dx >= 0.0f)
        {
            face = 0; // +X
            u = 0.5f + (-dz / ax) * 0.5f;
            v = 0.5f + (-dy / ax) * 0.5f;
        }
        else
        {
            face = 1; // -X
            u = 0.5f + (dz / ax) * 0.5f;
            v = 0.5f + (-dy / ax) * 0.5f;
        }
    }
    else if(ay >= ax && ay >= az)
    {
        if(dy >= 0.0f)
        {
            face = 2; // +Y
            u = 0.5f + (dx / ay) * 0.5f;
            v = 0.5f + (dz / ay) * 0.5f;
        }
        else
        {
            face = 3; // -Y
            u = 0.5f + (dx / ay) * 0.5f;
            v = 0.5f + (-dz / ay) * 0.5f;
        }
    }
    else
    {
        if(dz >= 0.0f)
        {
            face = 4; // +Z forward
            u = 0.5f + (dx / az) * 0.5f;
            v = 0.5f + (-dy / az) * 0.5f;
        }
        else
        {
            face = 5; // -Z back
            u = 0.5f + (-dx / az) * 0.5f;
            v = 0.5f + (-dy / az) * 0.5f;
        }
    }
    u = std::clamp(u, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);
}

/** Face texel center → unit direction (must match DirectionToCubemapUv). */
inline void CubemapUvToDirection(int face, float u, float v, float& dx, float& dy, float& dz)
{
    const float s = u * 2.0f - 1.0f;
    const float t = v * 2.0f - 1.0f;
    switch(face)
    {
        case 0: dx = 1.0f;  dy = -t;    dz = -s;    break; // +X
        case 1: dx = -1.0f; dy = -t;    dz = s;     break; // -X
        case 2: dx = s;     dy = 1.0f;  dz = t;     break; // +Y
        case 3: dx = s;     dy = -1.0f; dz = -t;    break; // -Y
        case 4: dx = s;     dy = -t;    dz = 1.0f;  break; // +Z
        case 5: dx = -s;    dy = -t;    dz = -1.0f; break; // -Z
        default: dx = 0.0f; dy = 0.0f; dz = 1.0f; break;
    }
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if(len > 1e-6f)
    {
        dx /= len;
        dy /= len;
        dz /= len;
    }
}

}

#endif
