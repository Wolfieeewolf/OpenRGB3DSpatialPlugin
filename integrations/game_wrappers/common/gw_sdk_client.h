// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

/* OpenRGB SDK :6742 — Spatial pkt 12 push / 11 poll / 13 end. Shims: PushFramesAsync only. */
namespace GwSdk
{

bool PushFrames(const void* data, std::size_t size); /* blocking — tools/tests */
bool PushFramesAsync(const void* data, std::size_t size); /* non-blocking; drops older */
bool EndSession(const char* source); /* pkt 13 blocking; source may be null */
bool EndSessionAsync(const char* source); /* DETACH best-effort */

bool IsConnected();
void Disconnect();

} // namespace GwSdk
