// SPDX-License-Identifier: GPL-2.0-or-later
// Plays a whole made-up Airborne session and prints everything the room would get, one
// line per change. Two builds that print the same feel the same.
#include "moha_game.h"
#include "ambx_gamehooks.h"

#include <string>
#include <cstdarg>
#include <cstdio>

static DWORD g_now = 100000;
extern "C" DWORD FakeTickCount(void) { return g_now; }
namespace GwCapture
{
void BeginSession() {}
void LogApi(const char*, const char*) {}
void LogApiAlways(const char* tag, const char* what)
{
    if(!std::strncmp(tag, "game.", 5) || !std::strncmp(tag, "pad.", 4))
        std::printf("%lu %s %s\n", g_now, tag, what);
}
void Logf(bool, const char* tag, const char* fmt, ...)
{
    char text[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    LogApiAlways(tag, text);
}
}
namespace AmbxGameHooks
{
#ifdef AMBX_GAMEHOOKS_TEST
bool TestInstall(void* base, int i);
#else
void TestGame(void* base, const wchar_t* kits);
#endif
}
using namespace FakeMoha;

static void Step(float bright = 0.3f)
{
    g_now += 10;
    if(g_now % 40 == 0)
        AmbxGameHooks::Picture(bright);
    if(g_now % 20 == 0)
        AmbxGameHooks::OnFrame();
    if(g_now % 30)
        return;
    std::uint32_t grid[27];
    for(int i = 0; i < 27; ++i)
        grid[i] = 0x00302010u + i;
    float fan[9]{}, rumble[9]{}, speed[9]{};
    std::uint8_t wave[9]{};
    const bool any = AmbxGameHooks::Mix(g_now, grid, fan, rumble, speed, wave);
    std::string l = any ? "on" : "off";
    char b[40];
    for(int c = 0; c < 9; ++c)
        std::snprintf(b, sizeof(b), " %.6f/%.6f/%.4f/%u", fan[c], rumble[c], speed[c], wave[c]), l += b;
    for(std::uint32_t g : grid)
        std::snprintf(b, sizeof(b), " %06X", g), l += b;
    static std::string last;
    if(l != last)
        std::printf("%lu %s\n", g_now, l.c_str());
    last = l;
}
static void Wait(int ms, float bright = 0.3f)
{
    for(int t = 0; t < ms; t += 10)
        Step(bright);
}
static void Move(float vx, float vy, float vz, int ms)
{
    for(int t = 0; t < ms; t += 10)
    {
        Pos()[0] += vx / 100, Pos()[1] += vy / 100, Pos()[2] += vz / 100;
        Step();
    }
}

int main(int argc, char** argv)
{
    (void)argc, (void)argv;
    Build();
#ifdef AMBX_GAMEHOOKS_TEST
    if(!AmbxGameHooks::TestInstall(image, 0))
        return 1;
#else
    wchar_t dir[MAX_PATH];
    MultiByteToWideChar(CP_UTF8, 0, argv[1], -1, dir, MAX_PATH);
    AmbxGameHooks::TestGame(image, dir);
#endif
    Wait(300, 0.f);                                   /* black window */
    Wait(6000, 0.13f), Wait(600, 0.f);                /* legal text, black */
    for(int i = 0; i < 1150; ++i)                     /* the logo */
        Step(0.2f + 0.15f * std::sin(i * .05f));
    Wait(1500, 0.f);
    for(int i = 0; i < 1000; ++i)                     /* the menu planes, then their loop */
        Animate(i * .01f, 10.f, 13), Animate(i * .01f, 20.f, 14), Step();
    for(int i = 0; i < 200; ++i)
        Animate(i * .01f, 20.f, 14), Step();
    Spawn(0, 0, 21440);
    Move(1950, 0, -120, 2500);                        /* plane, door, canopy, ground */
    Move(200, 0, -300, 500), Move(60, 0, -740, 1500), Move(60, 0, -430, 2500), Move(0, 0, 0, 2500);
    int yaw = 0, health = 600;
    for(float deg : {0.f, 180.f, 90.f, -90.f})        /* sprints: ahead, back, right, left */
    {
        Face(yaw += 9000);
        const float a = deg * kPi / 180 + yaw * 2 * kPi / 65536;
        Move(700 * std::cos(a), 700 * std::sin(a), 0, 1500), Move(0, 0, 0, 1200);
    }
    const float hits[][4] = {{0, 12, 0, 40},    {90, 12, 0, 60},   {-90, 30, 0, 90},  {180, 12, 0, 50}, {40, 60, 0, 40},
                             {0, 3, 0, 200},    {90, 12, 5, 60},   {-140, 12, -5, 45}, {10, 6, 0, 30}};
    for(const auto& h : hits)
    {
        Foe(h[0], h[1], h[2]);
        Health(health = health > 300 ? health - (int)h[3] : health + 200 - (int)h[3]);
        for(int t = 0; t < 500; t += 10)
            HitShake(h[0], .5f - t / 1000.f, .5f), Step();
        Wait(700);
    }
    Foe(180, 12, 0), HitShake(0, .5f, .5f), Wait(800);         /* old shooter, wrong side */
    for(float k : {3.f, 1.f, .4f, .15f})                       /* blasts, an idling truck */
    {
        for(int t = 0; t < 1500; t += 10)
            Shake(1.5f - t / 1000.f, 1.5f, 100 * k, 100 * k, 200 * k, k), Step();
        Wait(600);
    }
    for(unsigned type : {0u, 3u, 4u, 1u, 8u, 10u, 5u})         /* every weapon */
    {
        Weapon(type, 8), Wait(200);
        for(int n = 7; n >= 0; --n)
            Weapon(type, n), Wait(type == 0 ? 80 : 260);
    }
    WeaponXp(10.f), Wait(100), WeaponXp(26.f), Wait(1500);     /* an upgrade */
    Pos()[2] = 900.f, Wait(300);
    Move(0, 0, 420, 400), Move(0, 0, -950, 600), Move(0, 0, 0, 800); /* jump, hard landing */
    AmbxGameHooks::PadRumble(0, 40000, 20000), Wait(500), AmbxGameHooks::PadRumble(0, 0, 0);
    AmbxGameHooks::PadRumble(1, 0, 65535), Wait(6500);         /* one left on: let go after 5 s */
    Health(0), Wait(3000);
    controller[0x1E0 / 4] = 0, Wait(500);
    *(std::uint32_t*)(image + 0xDDD964) = 0x10, Wait(500);     /* bad pointers are harmless */
    return 0;
}
