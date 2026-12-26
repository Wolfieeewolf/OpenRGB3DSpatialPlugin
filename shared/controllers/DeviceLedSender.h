/*---------------------------------------------------------*\
| DeviceLedSender.h                                         |
|                                                           |
|   Sends each effect frame to the devices on one small     |
|   thread per device, so a device that is still writing    |
|   its last frame never holds up the effect loop or the    |
|   other devices. Public OpenRGB API only (SetColor /      |
|   UpdateLEDs).                                            |
|                                                           |
|   This file is part of the OpenRGB project                |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#pragma once

#include "RGBController.h"

#include <functional>

namespace DeviceLedSender
{
/* zone + LED in zone -> the device's LED index, from a cached copy of the zone layout.
   OpenRGB's zone getters take the device lock, so asking per LED while a device is busy
   writing stalled the caller. The cache is read on first use and again when OpenRGB's update
   callback reports a zone or device change. Window thread. */
bool GlobalLedIndex(RGBControllerInterface* controller, unsigned int zone, unsigned int led, unsigned int* out);

/* First LED index and LED count of a zone, from the same cache. Window thread. */
bool ZoneRange(RGBControllerInterface* controller, unsigned int zone, unsigned int* start, unsigned int* count);

/* True from OpenRGB's DETECTION_STARTED until the plugin has the new device list. While it is
   set, nothing may touch a controller: OpenRGB may free them (its rule for plugins). The effect
   loop, Actions and the 3D view check this and skip their frame. Any thread. */
bool IsPaused();

/* Effect loop / Actions (window thread): stage one LED's colour for this frame. Returns the colour it
   will show: a light that flashes too fast to be safe is held back (FlashLimiter), always. */
RGBColor Set(RGBControllerInterface* controller, unsigned int led, RGBColor color);

/* Effect loop: the frame for this device is complete; its sender thread writes it.
   A frame the device has not taken yet is merged into (newest colour per LED wins). */
void Flush(RGBControllerInterface* controller);

/* Effect loop, end of frame: send anything staged but not flushed (devices only some LEDs map to). */
void FlushRemaining();

/* OpenRGB is about to rescan or remove devices: stop every sender and drop all pointers.
   Nothing is sent until Resume(). Returns once no sender uses a device any more; that can take
   seconds when one of them is gone and OpenRGB still tries to write to it. before_wait runs ahead
   of that wait: a caller that already has the new device list queues its rebuild and Resume()
   there, so the other devices carry on. Safe from any thread. */
void Pause(const std::function<void()>& before_wait = {});

/* Devices are settled again and the plugin's scene points at the new ones. */
void Resume();

/* Plugin load. The library can stay in memory after an unload (always on Linux), so loading again
   has to undo Shutdown(). */
void Start();

/* Plugin unload: stop every sender. */
void Shutdown();

/* Called (from any thread) when OpenRGB hides or unhides a device we use; the handler should
   queue a refresh of the plugin's device lists to the window thread. */
void SetDeviceListChangedHandler(std::function<void()> handler);

/* True once since the last call if any watched device had its LEDs or mode updated, by this
   plugin or another (OpenRGB's update callback). The 3D view uses it to show colours set by
   other plugins and OpenRGB itself while the plugin's effects are stopped. Any thread. */
bool TakeLedsChanged();
}
