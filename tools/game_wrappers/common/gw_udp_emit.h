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

/* AmbxAux=3: 9×RGB fan/rumble/speed + 9×wave ids; floats 0..1 (null→0). */
void EmitAmbxAux(const float* fan9,
                 const float* rumble9,
                 const float* speed9,
                 const char* source,
                 const std::uint8_t* wave9 = nullptr);

void FlushDevices(const char* source);
void ClearDevices();

/* pkt 13 + clear local grids (prefer over Flush+Clear on UnInit/exit). */
void PushEndSession(const char* source);

} // namespace GwUdp
