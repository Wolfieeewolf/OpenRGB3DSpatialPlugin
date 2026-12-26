// SPDX-License-Identifier: GPL-2.0-or-later
// Game-wrapper GW01 frames → GameLightingBridge (OpenRGB SDK pkt 12).
// Sent by the OpenRGB3DSpatialGameWrappers repo; its docs/PROTOCOL.md says how to change this safely.

#ifndef GAMELIGHTINGFORMAT_H
#define GAMELIGHTINGFORMAT_H

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace GameLightingFormat
{

inline constexpr char kMagic[4] = {'G', 'W', '0', '1'};

enum class FrameType : std::uint8_t
{
    DeviceGrid = 2,  /**< RGB888 matrix; value 2 is on-wire stable */
    AmbxAux = 3,     /**< amBX fan/rumble: 1×9 RGB=(fan,rumble,speed)×255, then 9×u8 waveform ids */
    SemanticCue = 4, /**< Named state/event cue (iCUE CgSDK); wash RGB hint + active set */
};

enum class DeviceId : std::uint8_t
{
    Keyboard = 0,
    Mouse = 1,
    Mousepad = 2,
    Headset = 3,
    Keypad = 4,
    ChromaLink = 5,
    Speaker = 6, /**< Logitech speaker zones (LogiLed Speaker target) */
    Count = 7,
};

/** Winner / active entry kind for FrameType::SemanticCue. */
enum class SemanticCueKind : std::uint8_t
{
    None = 0,
    State = 1,
    Event = 2,
};

inline constexpr std::uint8_t kDeviceCount = static_cast<std::uint8_t>(DeviceId::Count);

/** Keyboard 6×22; mouse CUSTOM2 is 9×7 — keep headroom for future devices. */
inline constexpr std::uint8_t kMaxGridRows = 16;
inline constexpr std::uint8_t kMaxGridCols = 32;
inline constexpr std::uint16_t kMaxGridCells = static_cast<std::uint16_t>(kMaxGridRows) * kMaxGridCols;

inline constexpr std::uint8_t kDeviceGridFlagActive = 1u;
inline constexpr std::uint8_t kSemanticCueFlagHasWash = 1u;
inline constexpr std::uint8_t kMaxSemanticCueActives = 16;

#pragma pack(push, 1)

/**
 * Full matrix for one device. Payload is rows*cols RGB triplets (R,G,B bytes)
 * immediately after this header. Max rows*cols = kMaxGridCells.
 */
struct DeviceGridHeader
{
    char magic[4];
    std::uint32_t sequence;
    std::uint64_t timestamp_ms;
    std::uint8_t frame_type; /**< FrameType::DeviceGrid */
    char source[24];
    std::uint8_t device_id; /**< DeviceId */
    std::uint8_t rows;
    std::uint8_t cols;
    std::uint8_t flags; /**< kDeviceGridFlagActive */
};

/**
 * Named cue snapshot (CgSDK states/events). Payload is active_count × SemanticCueActiveEntry.
 * source[] stays at the same offset as DeviceGridHeader so SDK arbitration stays shared.
 */
struct SemanticCueHeader
{
    char magic[4];
    std::uint32_t sequence;
    std::uint64_t timestamp_ms;
    std::uint8_t frame_type; /**< FrameType::SemanticCue */
    char source[24];
    std::uint8_t winner_kind;     /**< SemanticCueKind */
    std::uint8_t winner_priority; /**< 0..255 */
    std::uint8_t active_count;    /**< entries after this header; ≤ kMaxSemanticCueActives */
    std::uint8_t flags;           /**< kSemanticCueFlagHasWash */
    char game[32];
    char winner[48];
    std::uint8_t wash_r;
    std::uint8_t wash_g;
    std::uint8_t wash_b;
    std::uint8_t reserved;
};

struct SemanticCueActiveEntry
{
    char name[40];
    std::uint8_t kind;     /**< SemanticCueKind */
    std::uint8_t priority; /**< 0..255 */
    std::uint8_t reserved[2];
};

#pragma pack(pop)

inline constexpr std::size_t kDeviceGridHeaderSize = sizeof(DeviceGridHeader);
inline constexpr std::size_t kSemanticCueHeaderSize = sizeof(SemanticCueHeader);
inline constexpr std::size_t kSemanticCueActiveEntrySize = sizeof(SemanticCueActiveEntry);

static_assert(kDeviceGridHeaderSize == 45, "DeviceGridHeader size");
static_assert(kSemanticCueHeaderSize == 129, "SemanticCueHeader size");
static_assert(kSemanticCueActiveEntrySize == 44, "SemanticCueActiveEntry size");
static_assert(offsetof(SemanticCueHeader, source) == offsetof(DeviceGridHeader, source),
              "SemanticCue source offset must match DeviceGrid");

inline bool IsMagic(const char* data, std::size_t size)
{
    return size >= 4 && data[0] == kMagic[0] && data[1] == kMagic[1] && data[2] == kMagic[2] &&
           data[3] == kMagic[3];
}

/** amBX payload: fan, rumble and speed for 9 cells, then (when the game names them) 9 waveform ids. */
inline constexpr std::size_t kAmbxAuxLevels = 27;
inline constexpr std::size_t kAmbxAuxWaves = 9;

/** Length of the frame at the start of `data`, or 0 when there is no whole, valid one. Frames follow
 *  each other in one packet, so more may come after it. */
inline std::size_t FrameSize(const char* data, std::size_t size)
{
    if(!data || size < kDeviceGridHeaderSize || !IsMagic(data, size))
    {
        return 0;
    }
    DeviceGridHeader hdr{};
    std::memcpy(&hdr, data, sizeof(hdr));
    std::size_t need = 0;
    switch((FrameType)hdr.frame_type)
    {
        case FrameType::DeviceGrid:
            if(hdr.device_id >= kDeviceCount || hdr.rows == 0 || hdr.cols == 0 || hdr.rows > kMaxGridRows ||
               hdr.cols > kMaxGridCols)
            {
                return 0;
            }
            need = kDeviceGridHeaderSize + (std::size_t)hdr.rows * hdr.cols * 3u;
            break;
        case FrameType::AmbxAux:
        {
            if(hdr.rows != 1 || hdr.cols != 9)
            {
                return 0;
            }
            need = kDeviceGridHeaderSize + kAmbxAuxLevels;
            const bool more = size > need && !IsMagic(data + need, size - need);
            need += more ? kAmbxAuxWaves : 0u;
            break;
        }
        case FrameType::SemanticCue:
        {
            if(size < kSemanticCueHeaderSize)
            {
                return 0;
            }
            SemanticCueHeader cue{};
            std::memcpy(&cue, data, sizeof(cue));
            if(cue.active_count > kMaxSemanticCueActives)
            {
                return 0;
            }
            need = kSemanticCueHeaderSize + (std::size_t)cue.active_count * kSemanticCueActiveEntrySize;
            break;
        }
    }
    return size >= need ? need : 0;
}

inline const char* DeviceName(DeviceId id)
{
    switch(id)
    {
        case DeviceId::Keyboard: return "Keyboard";
        case DeviceId::Mouse: return "Mouse";
        case DeviceId::Mousepad: return "Mousepad";
        case DeviceId::Headset: return "Headset";
        case DeviceId::Keypad: return "Keypad";
        case DeviceId::ChromaLink: return "ChromaLink";
        case DeviceId::Speaker: return "Speakers";
        default: return "Unknown";
    }
}

} // namespace GameLightingFormat

#endif
