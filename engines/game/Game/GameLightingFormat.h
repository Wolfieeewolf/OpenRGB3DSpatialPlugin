// SPDX-License-Identifier: GPL-2.0-or-later
// Game-wrapper GW01 frames → GameLightingBridge (OpenRGB SDK pkt 12).
// Keep integrations/game_wrappers/common/gw_udp_emit.* (shared by every vendor shim) in sync with this layout.

#ifndef GAMELIGHTINGFORMAT_H
#define GAMELIGHTINGFORMAT_H

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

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
inline constexpr std::size_t kDeviceGridMaxFrameSize = kDeviceGridHeaderSize + (std::size_t)kMaxGridCells * 3u;
inline constexpr std::size_t kSemanticCueHeaderSize = sizeof(SemanticCueHeader);
inline constexpr std::size_t kSemanticCueActiveEntrySize = sizeof(SemanticCueActiveEntry);
inline constexpr std::size_t kSemanticCueMaxFrameSize =
    kSemanticCueHeaderSize + (std::size_t)kMaxSemanticCueActives * kSemanticCueActiveEntrySize;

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

/** Flat Keyboard 1×1 wash frame (CS2 GSI / LightFX-style semantic wash). */
template<typename Byte>
inline void AppendKeyboardWash1x1(std::vector<Byte>& out,
                                  const char* source,
                                  std::uint32_t sequence,
                                  std::uint64_t timestamp_ms,
                                  std::uint8_t r,
                                  std::uint8_t g,
                                  std::uint8_t b)
{
    DeviceGridHeader hdr{};
    std::memcpy(hdr.magic, kMagic, 4);
    hdr.sequence = sequence;
    hdr.timestamp_ms = timestamp_ms;
    hdr.frame_type = static_cast<std::uint8_t>(FrameType::DeviceGrid);
    std::memset(hdr.source, 0, sizeof(hdr.source));
    if(source)
    {
        const std::size_t n = std::strlen(source);
        std::memcpy(hdr.source, source, n < sizeof(hdr.source) ? n : sizeof(hdr.source) - 1);
    }
    hdr.device_id = static_cast<std::uint8_t>(DeviceId::Keyboard);
    hdr.rows = 1;
    hdr.cols = 1;
    hdr.flags = kDeviceGridFlagActive;

    const std::size_t off = out.size();
    out.resize(off + sizeof(hdr) + 3);
    std::memcpy(out.data() + off, &hdr, sizeof(hdr));
    out[off + sizeof(hdr) + 0] = static_cast<Byte>(r);
    out[off + sizeof(hdr) + 1] = static_cast<Byte>(g);
    out[off + sizeof(hdr) + 2] = static_cast<Byte>(b);
}

} // namespace GameLightingFormat

#endif
