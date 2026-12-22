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

/** The kit's outputs, in the order the panel lists them. More can join later (for example
    once OpenRGB has fans of its own). */
enum Output : int
{
    LeftFan = 0,
    RightFan,
    LeftRumbler,
    RightRumbler,
    kOutputCount
};
constexpr const char* kOutputName[kOutputCount] = {"Left fan", "Right fan", "Left rumbler", "Right rumbler"};
constexpr const char* kOutputKey[kOutputCount] = {"fan_left", "fan_right", "rumble_left", "rumble_right"}; /* saved */

/** Where an output is: a compass cell (NW0 N1 NE2 / W3 C4 E5 / SW6 S7 SE8), or one of these. */
constexpr int kSpotOff = -1;
constexpr int kSpotAnywhere = 9;

struct Place
{
    int spot = kSpotOff;
    int strength = 100; /* percent */
};
void SetPlace(int output, Place place);
Place GetPlace(int output);

/** How near compass cell `cell` is to an output at `spot`: 0 out of reach, 1 in reach,
    2 its own cell or one beside it. `reach` counts 45 degree steps round the rim. The
    centre cell reaches everyone, and an output in the centre or anywhere takes all. */
inline int CellNear(int cell, int spot, int reach)
{
    static constexpr int kRim[9] = {0, 1, 2, 7, -1, 3, 6, 5, 4}; /* steps clockwise from NW */
    if(spot < 0 || spot > kSpotAnywhere || cell < 0 || cell > 8)
        return 0;
    if(cell == 4 || spot == 4 || spot == kSpotAnywhere)
        return 1;
    const int around = (kRim[cell] - kRim[spot] + 8) % 8;
    const int steps = around > 4 ? 8 - around : around;
    return steps > reach ? 0 : steps <= 1 ? 2 : 1;
}

/** The strongest cell in reach, or -1 when all are 0. Between equals the nearer wins. */
template<class Levels9> int StrongestCell(const Levels9& levels, int spot, int reach)
{
    int best = -1;
    for(int near_by = 2; near_by >= 1; --near_by)
        for(int c = 0; c < 9; ++c)
            if(CellNear(c, spot, reach) == near_by && levels[(unsigned)c] > (best < 0 ? 0.f : levels[(unsigned)best]))
                best = c;
    return best;
}

/** Wind has a direction, so a fan takes its own spot and those beside it. A rumbler is felt
    in the body: it takes the whole half of the room it is in. */
constexpr int kFanReach = 1;
constexpr int kRumbleReach = 2;

/** True on the output thread while it is setting the kit's levels. The controller signals
    SETDEVICESPECIFICCONFIGURATION for each write; these writes never change zones or LEDs. */
bool InOwnWrite();

} // namespace AmbxHapticsOutput

#endif
