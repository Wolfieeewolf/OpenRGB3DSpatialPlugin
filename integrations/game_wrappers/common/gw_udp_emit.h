// SPDX-License-Identifier: GPL-2.0-or-later
//
// Build GW01 DeviceGrid / AmbxAux / SemanticCue and push via OpenRGB SDK :6742 (pkt 12).
// Namespace name is historical; there is no UDP path.
#pragma once

#include <cstdint>

namespace GwUdp
{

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

/** Matches GameLightingFormat::SemanticCueKind. */
enum class CueKind : std::uint8_t
{
    None = 0,
    State = 1,
    Event = 2,
};

struct SemanticCueActive
{
    const char* name = nullptr; /**< truncated to 39 chars on wire */
    CueKind kind = CueKind::None;
    std::uint8_t priority = 0;
};

void SetDeviceColorRef(DeviceId id, std::uint32_t color, const char* source);

/** Full COLORREF grid (row-major) as GW01 DeviceGrid. */
void SetDeviceGridColorRef(DeviceId id,
                           const std::uint32_t* colors,
                           int rows,
                           int cols,
                           const char* source);

/* AmbxAux=3: 9×RGB fan/rumble/speed + 9×wave ids; floats 0..1 (null→0). */
void EmitAmbxAux(const float* fan9,
                 const float* rumble9,
                 const float* speed9,
                 const char* source,
                 const std::uint8_t* wave9 = nullptr);

/**
 * SemanticCue=4: named winner + active set (+ optional wash COLORREF as RGB hint).
 * Pushes immediately (same async SDK path as FlushDevices). actives may be null when count=0.
 */
void EmitSemanticCue(const char* source,
                     const char* game,
                     const char* winner,
                     CueKind winner_kind,
                     std::uint8_t winner_priority,
                     std::uint32_t wash_colorref,
                     bool has_wash,
                     const SemanticCueActive* actives,
                     std::uint8_t active_count);

void FlushDevices(const char* source);
void ClearDevices();

/* pkt 13 + clear local grids (prefer over Flush+Clear on UnInit/exit). */
void PushEndSession(const char* source);

} // namespace GwUdp
