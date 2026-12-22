// SPDX-License-Identifier: GPL-2.0-or-later
// Compact rumble waveform ids for AmbxAux (wire + snapshot). The game wrappers repo has the same
// ids (ambx/cube/ambx_waveform.h): add at the end, in both.

#ifndef OPENRGB_AMBX_WAVEFORM_H
#define OPENRGB_AMBX_WAVEFORM_H

#include <cstdint>
#include <cstring>

namespace AmbxWave
{

/* Stable wire ids — append only; 0 = none. */
enum Id : std::uint8_t
{
    None = 0,
    Hit = 1,
    Thud = 2,
    Explosion = 3,
    Shot = 4,
    Road = 5,
    Soft = 6,
    Hard = 7,
    Quake = 8,
    Engine = 9,
    Crash = 10,
    Boing = 11,
    Rattle = 12,
    Thunder = 13,
    Other = 255,
};

} // namespace AmbxWave

#endif
