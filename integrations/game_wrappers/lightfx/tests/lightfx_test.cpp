// SPDX-License-Identifier: GPL-2.0-or-later
// LightFX.dll with a made-up game: which of the 27 positions reach the plugin, and when.
#include "../lightfx_shim/LFX2.h"
#include "../../ambx/tests/check.h"
#include "../../common/gw_udp_emit.h"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <set>
#include <string>

static std::uint32_t g_grid[27];
static std::atomic<int> g_sends{0};
static std::atomic<int> g_dark{0}; /* sends with nothing lit */
namespace GwUdp
{
void SetDeviceGridColorRef(DeviceId, const std::uint32_t* colors, int rows, int cols, const char*)
{
    Check("sends 9 x 3", rows == 9 && cols == 3);
    std::memcpy(g_grid, colors, sizeof(g_grid));
    bool lit = false;
    for(std::uint32_t c : g_grid)
        lit = lit || c != 0;
    g_dark += lit ? 0 : 1;
}
void FlushDevices(const char*) { ++g_sends; }
void PushEndSession(const char*) {}
} // namespace GwUdp

/* The colour the plugin gets for one of the SDK's positions. */
static std::uint32_t At(int bit)
{
    return g_grid[(2 - bit % 9 / 3) * 9 + (2 - bit / 9) * 3 + bit % 3];
}
static void Restart()
{
    LFX_Release();
    LFX_Initialize();
}
constexpr unsigned kRed = 0xFFFF0000u, kGreen = 0xFF00FF00u, kBlue = 0xFF0000FFu;
constexpr std::uint32_t kR = RGB(255, 0, 0), kG = RGB(0, 255, 0), kB = RGB(0, 0, 255);

int main()
{
    LFX_Initialize();
    unsigned devices = 0, lights = 0;
    LFX_GetNumDevices(&devices);
    LFX_GetNumLights(0, &lights);
    Check("one device, 27 lights", devices == 1 && lights == 27);

    /* every position its own colour */
    for(unsigned i = 0; i < 27; ++i)
        LFX_Light(1u << i, 0xFF000000u | (i + 1));
    LFX_Update();
    bool all = true;
    for(int i = 0; i < 27; ++i)
        all = all && At(i) == RGB(0, 0, i + 1);
    Check("all 27 positions arrive apart", all);

    Restart();
    LFX_Light(LFX_ALL, kGreen);
    LFX_Update();
    all = true;
    for(int i = 0; i < 27; ++i)
        all = all && At(i) == kG;
    Check("LFX_ALL lights everything", all);

    /* near side only: left red, right blue. The rest of the room follows its own side. */
    Restart();
    LFX_Light(LFX_FRONT_LOWER_LEFT | LFX_FRONT_MIDDLE_LEFT | LFX_FRONT_UPPER_LEFT, kRed);
    LFX_Light(LFX_FRONT_LOWER_RIGHT | LFX_FRONT_MIDDLE_RIGHT | LFX_FRONT_UPPER_RIGHT, kBlue);
    LFX_Update();
    Check("near side only: the rear follows", At(18) == kR && At(21) == kR && At(20) == kB && At(26) == kB);

    /* the whole room, then one spot over it: only that spot changes */
    Restart();
    LFX_Light(LFX_ALL, kBlue);
    LFX_Update();
    LFX_Light(LFX_FRONT_MIDDLE_LEFT, kRed);
    LFX_Update();
    int red = 0, blue_left = 0;
    for(int i = 0; i < 27; ++i)
        red += At(i) == kR, blue_left += At(i) == kB;
    Check("one spot over the whole room stays one spot", red == 1 && blue_left == 26 && At(3) == kR);

    /* a left hit alone never lights the right */
    Restart();
    LFX_Light(LFX_ALL_LEFT, kRed);
    LFX_Update();
    all = true;
    for(int i = 2; i < 27; i += 3)
        all = all && At(i) == 0;
    Check("left only: the right stays dark", all && At(0) == kR);

    /* World of Tanks: left / right speaker, keyboard, logo */
    Restart();
    LFX_Light(LFX_FRONT_LOWER_LEFT, kRed);
    LFX_Light(LFX_FRONT_LOWER_RIGHT, kBlue);
    LFX_Light(LFX_FRONT_MIDDLE_CENTER, kGreen);
    LFX_Light(LFX_REAR_LOWER_CENTER, 0xFFFFFFFFu);
    LFX_Update();
    Check("four places: upper centre from the keyboard, rear from the logo",
          At(7) == kG && At(19) == RGB(255, 255, 255) && At(0) == kR && At(2) == kB);
    all = true;
    for(int i = 0; i < 27; ++i)
        all = all && At(i) != 0;
    Check("four places: no light stays dark", all);

    /* names: all different; the ones games look for are there */
    std::set<std::string> names;
    char name[64];
    for(unsigned i = 0; i < 27; ++i)
        if(LFX_GetLightDescription(0, i, name, sizeof(name)) == LFX_SUCCESS)
            names.insert(name);
    Check("27 different names", names.size() == 27);

    /* fades run between Updates */
    Restart();
    LFX_SetTiming(200);
    LFX_ActionColorEx(LFX_ALL, LFX_ACTION_MORPH, kRed, kBlue);
    LFX_Update();
    const std::uint32_t begin = At(0);
    Sleep(100);
    const std::uint32_t half = At(0);
    Sleep(250);
    Check("morph: starts red, mixes, ends and stays blue",
          GetRValue(begin) > 230 && GetRValue(half) > 20 && GetBValue(half) > 20 && At(0) == kB);
    LFX_ActionColorEx(LFX_ALL, LFX_ACTION_PULSE, kRed, kBlue);
    LFX_Update();
    bool blue = false, back = false;
    for(int i = 0; i < 60; ++i)
    {
        Sleep(10);
        blue = blue || GetBValue(At(0)) > 200;
        back = back || (blue && GetRValue(At(0)) > 200);
    }
    Check("pulse: there and back", blue && back);

    /* Reset, paint, Update every frame: never a dark flash */
    Restart();
    g_dark = 0;
    for(int i = 0; i < 30; ++i)
    {
        LFX_Reset();
        Sleep(5);
        LFX_Light(LFX_ALL, i & 1 ? kRed : kGreen);
        LFX_Update();
        Sleep(5);
    }
    Check("Reset before each frame does not flash", g_dark == 0);
    LFX_Reset(); /* and nothing after it: dead in Race The Sun */
    Sleep(250);
    Check("Reset alone goes dark", At(0) == 0 && g_dark > 0);

    LFX_Release();
    const int sends = g_sends;
    Sleep(100);
    Check("nothing after Release", g_sends == sends);
    return Done();
}
