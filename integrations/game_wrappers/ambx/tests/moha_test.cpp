// SPDX-License-Identifier: GPL-2.0-or-later
// The real wrapper code and the real, built MOHA kit against a make-believe game.
// moha_test <folder with moha.dll + moha.fx>
#include "moha_game.h"
#include "ambx_feel.h"
#include "ambx_gamehooks.h"
#include "check.h"

#include <cstdarg>
#include <cstdlib>
#include <string>

static DWORD g_now = 100000;
extern "C" DWORD FakeTickCount(void) { return g_now; }
static std::string g_events, g_from, g_kit_log, g_busy;
static int g_scenes = 0;
namespace GwCapture
{
void BeginSession() {}
void LogApiAlways(const char* tag, const char* what)
{
    const std::string t = tag, w = what;
    if(t == "game.event")
    {
        const std::string e = w.substr(w.find(' ') + 1);
        g_events += (g_events.empty() ? "" : ",") + e.substr(0, e.find(' '));
    }
    else if(t == "game.hit_from")
        g_from = w;
    else if(t == "fx.busy")
        g_busy = w;
    else if(t == "game.scene")
        ++g_scenes;
    else if(t.compare(0, 4, "kit.") == 0 || t.compare(0, 9, "gamehooks") == 0)
        g_kit_log += t + " " + w + "\n";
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
void TestGame(void* image, const wchar_t* kits);
bool TestKitOn();
}
using namespace FakeMoha;

static std::uint32_t grid[27];
static float fan[9], rumble[9], speed[9];
static std::uint8_t wave[9];
static void Mix()
{
    std::memset(grid, 0, sizeof(grid)), std::memset(fan, 0, sizeof(fan)), std::memset(rumble, 0, sizeof(rumble));
    AmbxGameHooks::Mix(g_now, grid, fan, rumble, speed, wave);
}
static void Step(int ms = 10)
{
    g_now += ms;
    AmbxGameHooks::OnFrame();
    Mix();
}
static void Wait(int ms)
{
    for(int t = 0; t < ms; t += 10)
        Step();
}
static float Max(const float* v, std::initializer_list<int> cells)
{
    float m = 0;
    for(int c : cells)
        m = v[c] > m ? v[c] : m;
    return m;
}
/* as the plugin's rumblers and front fans take them */
static float Left() { return Max(rumble, {0, 3, 6, 1, 4, 7}); }
static float Right() { return Max(rumble, {2, 5, 8, 1, 4, 7}); }
static float FanFront(int side) { return Max(fan, side < 0 ? std::initializer_list<int>{0, 1, 3, 4} : std::initializer_list<int>{2, 1, 5, 4}); }
static std::string Events() { std::string e; e.swap(g_events); return e; }

static void Loading(const wchar_t* kits)
{
    AmbxGameHooks::TestGame(image, kits);
    Step();
    Check("kit starts, all its hooks in", AmbxGameHooks::TestKitOn() && g_kit_log.find("10 hooks in") != std::string::npos);
    Check("its effects file has no mistakes", g_kit_log.find("moha.fx: effects loaded, 0 line(s) skipped") != std::string::npos);
    Wait(500);
    Check("menu, nobody there: quiet", Events().empty() && Left() == 0 && fan[4] == 0);
}

static void Scenes()
{
    const auto picture = [](int ms, float bright) {
        for(int t = 0; t < ms; t += 30)
            AmbxGameHooks::Picture(bright), Step(30);
    };
    picture(300, 0.f), picture(6000, .13f), picture(600, 0.f);
    Check("logo: silent during the legal text", Left() == 0);
    float peak = 0, peak_at = 0;
    for(int t = 0; t < 11500; t += 30)
    {
        AmbxGameHooks::Picture(.2f), Step(30);
        if(Left() > peak)
            peak = Left(), peak_at = 6.85f + t / 1000.f;
    }
    Check("logo: biggest when the camera flies through", g_scenes == 1 && peak > .6f && peak_at > 15.9f && peak_at < 16.7f);
    float l = 0, r = 0;
    for(int t = 0; t < 10000; t += 20)
        Animate(t / 1000.f, 10.001653671f, 13) /* as in Shell.xxx */, Step(20), l = Left() > l ? Left() : l, r = Right() > r ? Right() : r;
    Check("menu: planes rumble on both sides, slow throb", l > .45f && r > .45f && wave[3] == 9 && speed[3] < speed[5]);
    for(int t = 0; t < 2000; t += 20)
        Animate(t / 1000.f, 19.996448516f, 6), Step(20);
    Check("menu: the hovering loop is silent", Left() == 0 && fan[4] == 0 && g_scenes == 2);
}

static void Cutscenes()
{
    /* Husky, the hamlet gate: a grenade on the first frame, then nobody else's gunfire. */
    Events();
    float blast = 0, air = 0, after = 0, run = 0;
    for(int t = 0; t < 47000; t += 20)
    {
        Animate(t / 1000.f, 47.0911f, 8), Step(20);
        const float now_l = Left() < Right() ? Left() : Right();
        if(t < 1000)
            blast = now_l > blast ? now_l : blast, air = fan[4] > air ? fan[4] : air;
        else if(t > 2500)
            after = Left() > after ? Left() : after, run = fan[4] > run ? fan[4] : run;
    }
    Check("cutscene: the grenade blasts both sides, with wind", blast > .8f && air > .7f);
    Check("cutscene: then only the air of running", after == 0 && run > .3f && run < .5f);
    Wait(1000);
    for(int t = 20000; t < 21000; t += 20)
        Animate(t / 1000.f, 39.589f, 13), Step(20);
    Check("cutscene: joined half-way, no blasts of before", Left() == 0 && fan[4] == 0);
    int blasts = 0;
    for(int t = 0, on = 0; t < 4000; t += 20)
    {
        Animate((t < 600 ? t : t < 1600 ? 600 : t - 1000) / 1000.f, 39.589f, 13, t < 600 || t >= 1600 ? 2 : 6), Step(20);
        const int loud = Left() > .84f;
        blasts += loud && !on, on = loud;
    }
    Check("cutscene: each grenade once, paused or not", blasts == 2);
    Wait(3000);
    for(int t = 0; t < 2000; t += 20)
        Animate(t / 1000.f, 47.0911f, 9), Step(20);
    Check("another animation of that length: nothing", Left() == 0 && fan[4] == 0);
}

static void Jump()
{
    const auto move = [](float vx, float vz, int ms) {
        for(int t = 0; t < ms; t += 10)
            Pos()[0] += vx / 100, Pos()[2] += vz / 100, Step();
    };
    /* As logged in the game: the ride, 3 s standing at the door, the fall. */
    const auto fall = [&](const char* what, const char* events) {
        int full = -1;
        for(int t = 0; t < 1000; t += 10)
        {
            move(40, -.87f * t, 10);
            if(full < 0 && fan[4] > .9f)
                full = t;
        }
        std::printf("     full wind %d ms after the feet leave\n", full);
        Check(what, Events() == events && full >= 0 && full <= 450);
        Check("and it does not shake", Left() < .15f && Right() < .15f);
    };
    Spawn(0, 0, 21440);
    move(1950, -120, 2500);
    Check("plane ride: a breeze, a faint hum", Events() == "flying_start" && fan[4] > .1f && fan[4] < .3f && Left() < .2f);
    move(3400, -200, 2000);
    Check("a faster plane is still the plane", Events().empty() && fan[4] > .1f && fan[4] < .3f);
    move(0, 0, 1500);
    Check("at the open door: lots of wind", Events() == "plane_door,flying_stop" && fan[4] > .8f && Left() < .2f);
    move(150, 0, 1500);
    Check("which does not drop while waiting", Events().empty() && fan[4] > .8f);
    fall("the jump: full wind at once", "parachute_jump_start,plane_door_stop");
    move(1100, -700, 1000), move(60, -2510, 1000), move(60, -900, 3000);
    Check("under the canopy: one long wind", Events().empty() && fan[4] > .9f && Left() < .15f);
    move(0, 0, 300);
    Check("touch down: a thud", Events() == "parachute_jump_stop" && Left() > .5f);
    move(0, 0, 2500);
    Check("then quiet", fan[4] == 0 && Left() == 0);

    Pos()[2] = 20000;
    move(0, 0, 2500);
    Check("put into a standing plane: only a breeze", Events() == "flying_start" && fan[4] > .1f && fan[4] < .3f);
    move(2300, -200, 1500);
    Check("it starts to move: still one ride", Events().empty() && fan[4] < .3f);
    move(0, 0, 1000), Events();
    fall("and jump", "parachute_jump_start,plane_door_stop");
    move(0, 0, 2500), Events();

    Pos()[2] = 29500;
    fall("back in after dying: straight into the wind", "flying_start,parachute_jump_start,flying_stop");
    move(0, 0, 300), Pos()[2] = 160, move(0, 0, 2500), Events();
    Check("on the ground: quiet", fan[4] == 0 && Left() == 0);
}

static void Sprints()
{
    struct { const char* what; float deg; bool left, right; } k[] = {
        {"sprint forwards: both front fans", 0, true, true}, {"sprint backwards: front fans off", 180, false, false},
        {"strafe right: right fan only", 90, false, true}, {"strafe left: left fan only", -90, true, false}};
    int yaw = 0;
    for(const auto& v : k)
    {
        Face(yaw += 11000);
        const float a = v.deg * kPi / 180 + (yaw & 0xFFFF) * 2 * kPi / 65536;
        for(int t = 0; t < 1500; t += 10)
            Pos()[0] += 7 * std::cos(a), Pos()[1] += 7 * std::sin(a), Step();
        const float l = FanFront(-1), r = FanFront(1);
        Check(v.what, (v.left ? l > .3f : l < .03f) && (v.right ? r > .3f : r < .03f));
        Wait(1500);
    }
    Events();
}

static void Hits()
{
    struct { const char *what, *log; float deg, metres, up; bool left, right; int zone; } k[] = {
        {"from ahead", "ahead, 12 m, +0 deg up", 0, 12, 0, true, true, 1},
        {"from the right", "right, 12 m, +0 deg up", 90, 12, 0, false, true, 5},
        {"from the left", "left, 12 m, +0 deg up", -90, 12, 0, true, false, 3},
        {"from behind", "behind, 12 m, +0 deg up", 180, 12, 0, true, true, 7},
        {"from far", "ahead, 60 m, +0 deg up", 0, 60, 0, true, true, 1},
        {"from close", "ahead, 3 m, +0 deg up", 0, 3, 0, true, true, 1},
        {"from above right", "right, 13 m, +22 deg up", 90, 12, 4.85f, false, true, 5},
        {"from below ahead", "ahead, 13 m, -22 deg up", 0, 12, -4.85f, true, true, 19}};
    float start[8]{}, gap[8]{}, after[8]{}, late[8]{};
    int n = 0, health = 600;
    for(const auto& v : k)
    {
        Wait(1200), Events();
        Foe(v.deg, v.metres, v.up);
        Health(health = health > 200 ? health - 60 : 600);
        if(health == 600)
            Step(), Health(health -= 60);
        float l = 0, r = 0;
        int best = 0;
        for(int t = 0; t < 700; t += 10)
        {
            if(t < 500)
                HitShake(v.deg, .5f - t / 1000.f, .5f);
            Step();
            const float both = Left() > Right() ? Left() : Right();
            if(t < 50)
                l = Left() > l ? Left() : l, r = Right() > r ? Right() : r, start[n] = both;
            if(t == 30)
                for(int z = 0; z < 27; ++z)
                    best = (grid[z] & 255) > (grid[best] & 255) ? z : best;
            if(t == 170)
                gap[n] = both;
            if(t == 250)
                after[n] = both;
            if(t == 500)
                late[n] = both;
        }
        Check(v.what, g_from == v.log && (v.left ? l > .5f : l < .1f) && (v.right ? r > .5f : r < .1f) && best == v.zone);
        ++n;
    }
    Check("behind: a double knock", gap[3] < .25f && after[3] > .6f && gap[0] > .6f);
    Check("far: lighter and shorter", start[4] < .75f && after[4] < .35f && start[0] > .9f);
    Check("close: pushes on longer", late[5] > late[0] + .3f);
    Wait(1000), Foe(180, 12, 0), HitShake(0, .5f, .5f), Step();
    Check("a shooter on the wrong side is not believed", g_from == "ahead, distance unknown");
    Wait(1500), g_from.clear(), Shake(1, 1, 300, 300, 600, 3), Step();
    Check("an explosion shakes both sides", Left() > .9f && Right() > .9f && g_from.empty());
    Wait(1500), Shake(1, 1, 15, 15, 30, .15f), Step();
    Check("a small shake is small, and no wind", Left() > .15f && Left() < .3f && fan[4] == 0);
    Wait(1500), Events();
}

static void Pads()
{
    AmbxGameHooks::PadRumble(0, 40000, 20000), Step();
    Check("controller rumble is felt", Left() > .6f && Left() < .62f);
    g_now += 1500, Mix();
    Check("not while the game is stuck", Left() == 0);
    AmbxGameHooks::PadRumble(0, 0, 0), Step();
    AmbxGameHooks::PadRumble(1, 0, 65535), Wait(6000);
    Check("one left on lets go", Left() == 0);
    AmbxGameHooks::PadRumble(1, 0, 0);
}

static void Hands()
{
    /* The sides over the 600 ms after a sound: strongest left, strongest right, when. */
    struct Feel { float left = 0, right = 0; int last = 0; };
    const auto feel = [](const char* sound, const void* owner) {
        Wait(1000), Events();
        Sound(sound, owner);
        Feel f;
        for(int t = 0; t < 900; t += 10)
        {
            Step();
            f.left = Left() > f.left ? Left() : f.left, f.right = Right() > f.right ? Right() : f.right;
            f.last = Left() + Right() > 0.05f ? t : f.last;
        }
        return f;
    };
    Feel f = feel("WpnPing_PC_Garand", pawn);
    Check("Garand ping: a kick on the right that rings on", f.right > .7f && f.left < .25f && f.left > .1f && f.last > 450);
    f = feel("WpnReload_K98_BoltUp", pawn);
    Check("bolt up: right hand only", f.right > .35f && f.left == 0);
    f = feel("WpnReload_Springfield_BoltDown", pawn);
    Check("bolt home: right hand, and the stock in the left", f.right > .7f && f.left > .35f && f.left < .45f);
    f = feel("WpnReloadBolt_PC_Thompson", pawn);
    Check("Thompson bolt: left hand", f.left > .7f && f.right < .35f);
    f = feel("WpnReloadClipIn_PC_Thompson", pawn);
    Check("magazine in: left hand", f.left > .6f && f.right < .35f);
    f = feel("WpnReload_Garand_ClipIn", foe);
    Check("another soldier's reload is not felt", f.left + f.right == 0 && Events().empty());
    f = feel("WpnReload_NPC_K98_BoltUp", pawn);
    Check("nor an NPC sound, nor cloth", f.right == 0 && feel("WpnMvmt_Generic_Cloth_Mono", pawn).right == 0 && Events().empty());
    Sound("WpnReload_MP40_Bolt", pawn), Sound("WpnReload_MP40_Bolt", pawn), Step();
    Check("hands and gun with the same sound count once", Events() == "WpnReload_MP40_Bolt");
    Wait(1000);
}

static void Guns()
{
    struct Shot { std::string events; float left = 0, right = 0, back = 0; };
    const auto fire = [](const char* gun, unsigned type) {
        Hold(gun), Weapon(type, 8), Wait(1500), Events();
        Weapon(type, 7);
        Shot s;
        for(int t = 0; t < 600; t += 10)
        {
            Step();
            s.left = Left() > s.left ? Left() : s.left, s.right = Right() > s.right ? Right() : s.right;
            s.back = Max(fan, {7}) > s.back ? Max(fan, {7}) : s.back;
        }
        s.events = Events();
        return s;
    };
    /* weakest to strongest */
    struct { const char *gun, *event; unsigned type; } k[] = {
        {"MOHAMauser", "fire_mauser", 3}, {"MOHA_MP40", "fire_mp40", 0}, {"MOHAThompsonMP", "fire_thompson", 0},
        {"MOHAColt45", "fire_colt45", 3}, {"MOHAStg44", "fire_stg44", 0}, {"MOHAG43", "fire_g43", 4},
        {"MOHABar", "fire_bar", 0}, {"MOHAM1Garand", "fire_garand", 4}, {"MOHAK98", "fire_k98", 4},
        {"MOHASpringfield", "fire_springfield", 4}, {"MOHAM12CombatShotgun", "fire_m12_shotgun", 8}};
    float last = 0;
    bool each = true;
    for(const auto& g : k)
    {
        const Shot s = fire(g.gun, g.type);
        const bool ok = s.events == g.event && s.right >= last && s.left < s.right - .2f && s.back == 0;
        if(!ok)
            Check(g.gun, false);
        each = each && ok, last = s.right;
    }
    Check("each gun has its own shot, stronger in the trigger hand", each);
    Check("a pistol is held in the right hand only", fire("MOHAColt45", 3).left == 0 && fire("MOHAMauser", 3).left == 0);
    Shot s = fire("MOHAPanzerschreck", 6);
    Check("a rocket: roar on the right, air from behind", s.events == "fire_panzerschreck" && s.right > .95f && s.back > .85f);
    Check("a rifle grenade is not a rifle shot", fire("MOHAM1Garand", 1).events == "fire_grenade_launcher");
    s = fire("MOHAM1Garand", 10);
    Check("the mounted gun, not the rifle on the back", s.events == "fire_mounted_machinegun" && s.left > .85f);
    Check("a gun we do not know: by its type", fire("MOHASomething", 4).events == "fire_rifle");
    /* A burst must not blur into one buzz. */
    struct { const char* gun; int ms; } autos[] = {{"MOHAThompson", 70}, {"MOHA_MP40", 90}, {"MOHAStg44", 130}, {"MOHABar", 130}};
    bool gaps = true;
    for(const auto& a : autos)
    {
        Hold(a.gun), Weapon(0, 30), Wait(1500);
        for(int n = 29; n > 20; --n)
        {
            float low = 1, high = 0;
            Weapon(0, n);
            for(int t = 0; t < a.ms; t += 10)
                Step(), low = Right() < low ? Right() : low, high = Right() > high ? Right() : high;
            gaps = gaps && low < high * .5f;
        }
    }
    Check("automatic fire stays separate knocks", gaps);
    Wait(1500), Events(), pawn[0x3A4 / 4] = 0;
}

static void Busy()
{
    /* A held right-hand shot of 300 ms every second, 20 s: three tenths, ten pieces. */
    AmbxFeel::LoadFx("event tick\n  rumble hard 0.8 cells=right hold=300\n", "test");
    Wait(12000);
    for(int n = 0; n < 20; ++n)
        AmbxFeel::Trigger("tick"), Wait(1000);
    int on = 0, left = 0, right = 0, strong = 0, pieces = 0;
    float longest = 0;
    std::printf("     %s\n", g_busy.c_str());
    sscanf_s(g_busy.c_str(), "rumble %d%% (left %d%% right %d%% strong %d%%) in %d pieces, longest %f", &on, &left, &right, &strong, &pieces, &longest);
    Check("the log says how busy it is, and from what", on >= 28 && on <= 32 && left == 0 && right == on && strong == on && pieces >= 10
          && pieces <= 11 && longest > .27f && longest < .33f && g_busy.find("from tick") != std::string::npos);
    Wait(11000), g_busy.clear(), Wait(25000); /* past the window the last one is in */
    Check("and nothing while all is quiet", g_busy.empty());
}

static void TextFormat()
{
    using namespace AmbxFeel;
    const int bad = LoadFx("event mine\n  fan 0.5 hold=100000\n  fan 2\n  rumble wobble 0.5\n  light red 1\n  fan 0.25 cells=se,nw hold=500\nnonsense\n"
                           "event\nscene s\n  1 left=0.5\n  0.5 left=1\n", "test");
    Check("bad lines are counted, the rest still works", bad == 7);
    Trigger("mine"), Mix();
    LoadFx("event one two\n  rumble hard 0.5 cells=left at=300 hold=100\n", "test");
    Trigger("two"), Mix();
    Check("at= waits", Left() == 0);
    Wait(350);
    Check("then plays, on its side", Left() == .5f && Right() == 0);
    Wait(1000), Trigger("mine"), Mix();
    Check("cells by name", fan[8] == .25f && fan[0] == .25f && fan[4] == 0);
    Wait(1500);
    LoadFx("event hit_normal\n  fan 0.75 hold=500\n", "test");
    Trigger("hit_normal"), Mix();
    Check("a kit replaces a standard event whole", fan[4] == .75f && Left() == 0);
    Trigger("no_such_event"), Trigger("fire_rifle"), Mix();
    Check("the others stay standard", Left() > .8f);
}

int main(int argc, char** argv)
{
    if(argc < 2)
        return 2;
    wchar_t kits[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, argv[1], -1, kits, MAX_PATH);
    Build();
    if(argc > 2) /* "other-build": one byte differs */
    {
        image[0x5814A6] ^= 1;
        std::uint8_t before[64];
        std::memcpy(before, image + 0x581493, 64);
        AmbxGameHooks::TestGame(image, kits);
        Step();
        Check("another build: kit stays out, nothing touched", !AmbxGameHooks::TestKitOn() && !std::memcmp(before, image + 0x581493, 64));
        AmbxGameHooks::PadRumble(0, 40000, 0), Step();
        Check("standard effects still work", Left() > .5f);
        return Done();
    }
    Loading(kits), Scenes(), Cutscenes(), Jump(), Sprints(), Hits(), Pads(), Hands(), Guns(), Busy(), TextFormat();
    Health(0), Wait(100), Health(600), Wait(100), Health(0), Wait(100);
    Check("death", Events().find("player_death") != std::string::npos);
    controller[0x1E0 / 4] = 0, Step(), *(std::uint32_t*)(image + 0xDDD964) = 0x10, Step();
    Check("bad pointers are harmless", true);
    return Done();
}
