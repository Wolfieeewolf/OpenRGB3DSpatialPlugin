// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstddef>
#include <cstdint>

/**
 * OpenRGB SDK client for game-wrapper GW01 (Minecraft-shaped).
 * Connect :6742 → find Spatial plugin → pkt 12 push / 11 poll.
 * Injected shims must use PushFramesAsync (never block the game thread).
 */
namespace GwSdk
{

/** Blocking push (out-of-process tools / tests). */
bool PushFrames(const void* data, std::size_t size);

/**
 * Non-blocking: copy latest blob and wake a worker (drops older pending).
 * Safe on game/shim threads.
 */
bool PushFramesAsync(const void* data, std::size_t size);

/**
 * Tell Spatial to drop the live GW01 snapshot (pkt 13).
 * Blocking — use from tools / UnInit. `source` may be null.
 */
bool EndSession(const char* source);

/** Queue EndSession on the async worker (best-effort from DETACH). */
bool EndSessionAsync(const char* source);

bool IsConnected();
void Disconnect();

} // namespace GwSdk
