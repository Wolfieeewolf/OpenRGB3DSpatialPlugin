// SPDX-License-Identifier: GPL-2.0-only
//
// Build GW01 DeviceGrid / AmbxAux and push via OpenRGB SDK :6742 (pkt 12).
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
    Count = 6,
};

void SetDeviceColorRef(DeviceId id, std::uint32_t color, const char* source);

/** Full COLORREF grid (row-major) as GW01 DeviceGrid. */
void SetDeviceGridColorRef(DeviceId id,
                           const std::uint32_t* colors,
                           int rows,
                           int cols,
                           const char* source);

/**
 * amBX fan/rumble sideband (FrameType AmbxAux=3).
 * Payload: 9×RGB (fan, rumble, speed)×255, then 9×uint8 waveform ids (AmbxWave::Id).
 * `fan9` / `rumble9` / `speed9` are 9 compass intensities in 0..1 (nullable → zeros).
 * `wave9` may be null → all None.
 */
void EmitAmbxAux(const float* fan9,
                 const float* rumble9,
                 const float* speed9,
                 const char* source,
                 const std::uint8_t* wave9 = nullptr);

void FlushDevices(const char* source);
void ClearDevices();

/**
 * Tell Spatial the wrapper session ended (SDK pkt 13) and clear local grids.
 * Prefer this over Flush+Clear on UnInit / process exit.
 */
void PushEndSession(const char* source);

} // namespace GwUdp
