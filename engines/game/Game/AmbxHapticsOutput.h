// SPDX-License-Identifier: GPL-2.0-or-later
// Drives a real amBX kit's two fans and two rumble motors from game wrapper data.
//
// amBX games send fan / rumble per compass cell (GW01 AmbxAux, see GameLightingBridge). This
// output folds the 9 cells into the kit's left and right fan and left and right rumble motor,
// shapes rumble waveforms in software (the kit has plain motors), and hands the four levels to
// the OpenRGB amBX controller through its device-specific configuration keys:
//   fan_left, fan_right, rumble_left, rumble_right (0..255)
// The keys need an OpenRGB build whose amBX controller has them; without them nothing is sent.

#ifndef AMBXHAPTICSOUTPUT_H
#define AMBXHAPTICSOUTPUT_H

class OpenRGBPluginAPIInterface;

namespace AmbxHapticsOutput
{

/** Start the output thread (plugin Load). */
void Start(OpenRGBPluginAPIInterface* api);

/** Stop the output thread; fans and rumble are set to 0 first (plugin Unload). */
void Stop();

/** A Game wrapper effect began / stopped using the output. It runs while at least one does. */
void AddUser();
void RemoveUser();

/** OpenRGB is about to change its device list: forget the amBX controller (it may be freed). */
void Pause();

/** The device list settled: look for the amBX controller again. */
void Resume();

/** An amBX kit with fan and rumble keys is connected (for the UI). */
bool HasKit();

/** True on the output thread while it is setting the kit's levels. The controller signals
    SETDEVICESPECIFICCONFIGURATION for each write; these writes never change zones or LEDs. */
bool InOwnWrite();

} // namespace AmbxHapticsOutput

#endif
