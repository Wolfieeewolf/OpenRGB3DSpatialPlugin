// SPDX-License-Identifier: GPL-2.0-or-later
// The Oblivion kit's reasoning: made-up values in, events out.
#include "../kits/oblivion/oblivion_kit.cpp"
#include "check.h"

#include <string>

static std::string g_events;
static const AmbxKitHost kHost = []
{
    AmbxKitHost h{};
    h.event = [](const char* name, const char*) { g_events += (g_events.empty() ? "" : ",") + std::string(name); };
    h.note = [](const char*) {};
    h.wind_from = [](float) {};
    return h;
}();
static std::uint32_t T = 1000;
static int V[3] = {100, 80, 200};
static float M[3] = {100, 80, 200};
static float P[3] = {0, 0, 0};
static unsigned C = 0;
static void St(int ms = 33)
{
    T += ms;
    ObSample o{};
    for(int i = 0; i < 3; i++)
        o.value[i] = V[i], o.most[i] = M[i], o.pos[i] = P[i];
    for(int i = 0; i < OB_CONDS; i++)
        o.cond[i] = (C >> i) & 1u;
    ObStep(o, T);
}
static std::string Take()
{
    std::string r;
    r.swap(g_events);
    return r;
}
static void Ck(const char* w, const std::string& want) { Check(w, Take() == want); }
enum
{
    MENU = 1,
    DEAD = 2,
    SNEAK = 4,
    WEAP = 8,
    SWIM = 16,
    HORSE = 32
};
int main()
{
    g_host = &kHost;
    St();
    St();
    Ck("start: nothing", "");
    V[0] -= 6;
    St();
    Ck("small hit", "hit_normal");
    V[0] -= 15;
    St();
    Ck("bigger hit", "hit_double");
    V[0] -= 30;
    St();
    Ck("huge hit", "hit_severe");
    for(int i = 0; i < 10; i++)
    {
        V[0] -= 1;
        St();
    }
    Ck("poison ticks: nothing", "");
    V[0] = 100;
    St();
    Ck("healed: nothing", "");
    C = WEAP;
    V[2] -= 6;
    St();
    Ck("sword swing", "swing");
    V[2] -= 25;
    St();
    Ck("power swing", "swing_heavy");
    C = 0;
    V[2] -= 30;
    St();
    Ck("jump: no swing", "");
    for(int i = 0; i < 40; i++)
    {
        V[2] = V[2] > 50 ? V[2] - 2 : V[2];
        St();
    }
    Ck("stamina low once", "tired");
    V[2] = 60;
    St();
    Ck("still low: no repeat", "");
    V[2] = 200;
    St();
    for(int i = 0; i < 60; i++)
    {
        V[2] -= V[2] > 60 ? 3 : 0;
        St();
    }
    Ck("low again after recovering", "tired");
    V[2] = 200;
    St();
    V[1] -= 20;
    St();
    St();
    St();
    St();
    St();
    St();
    St();
    St();
    St();
    Ck("spell sweeps back to front", "cast_1,cast_2,cast_3");
    C = SNEAK;
    St();
    C = 0;
    St();
    Ck("sneak", "sneak_start,sneak_stop");
    C = MENU;
    St();
    V[0] = 20;
    V[1] = 80;
    St();
    C = 0;
    St();
    St();
    Ck("menu / loaded save: nothing", "");
    V[0] = 100;
    St();
    Take();
    C = SNEAK;
    St();
    Take();
    C = SNEAK | MENU;
    St();
    Ck("menu while sneaking undims", "sneak_stop");
    C = 0;
    St();
    St();
    Take();
    C = HORSE;
    for(int i = 0; i < 20; i++)
    {
        P[0] += 20;
        St();
    }
    Ck("horse gallop", "gallop_start");
    for(int i = 0; i < 10; i++)
        St();
    Ck("horse stops", "gallop_stop");
    C = 0;
    for(int i = 0; i < 20; i++)
    {
        P[2] -= 30;
        St();
    }
    for(int i = 0; i < 9; i++)
        St();
    Ck("fall and land", "falling_start,falling_stop,landed");
    for(int i = 0; i < 20; i++)
    {
        P[2] -= 50;
        St();
    }
    for(int i = 0; i < 9; i++)
        St();
    Ck("long fall", "falling_start,falling_stop,landed_hard");
    for(int i = 0; i < 30; i++)
    {
        P[0] += 13;
        P[2] -= 9;
        St();
    }
    Ck("running downhill: nothing", "");
    P[0] += 90000;
    St(120);
    St();
    Ck("through a door: nothing", "");
    T += 3000;
    V[0] = 60;
    St();
    St();
    Ck("after a long load: nothing", "");
    V[0] = 0;
    C = DEAD;
    St();
    St();
    St();
    Ck("death once", "player_death");
    C = 0;
    V[0] = 100;
    T += 2000;
    St();
    St();
    Ck("reloaded: nothing", "");
    return Done();
}
