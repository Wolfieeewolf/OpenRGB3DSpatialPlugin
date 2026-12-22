// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

/* OpenRGB SDK :6742 — Spatial pkt 12 push / 11 poll / 13 end. Shims: PushFramesAsync only. */
namespace GwSdk
{

/** One GW01 frame. A newer frame of the same slot replaces the older one. */
struct Frame
{
    int slot = 0;
    std::vector<unsigned char> bytes;
};

bool PushFrames(const void* data, std::size_t size); /* blocking — tools/tests */
/** Never blocks. While OpenRGB can't be reached the newest frame of each slot is kept, then sent. */
void PushFramesAsync(std::vector<Frame>&& frames);
bool EndSession(const char* source); /* pkt 13 blocking; source may be null */
bool EndSessionAsync(const char* source); /* DETACH best-effort */

bool IsConnected();
void Disconnect();

} // namespace GwSdk
