// SPDX-License-Identifier: GPL-2.0-or-later
/* The Elder Scrolls IV: Oblivion 1.2.0416: hits, swings, spells, stamina, sneaking,
 * riding and falling. No hooks: the values come from the game's own functions, called on
 * its main thread. */
#include "../ambx_kit.h"

#include <cmath>

namespace
{
/* Philips' Fx001 read the health / magicka / stamina bars and the sneak eye off
 * the screen. We ask the game: 1.2.0416 keeps the player at a fixed address, and
 * the condition functions of its script language ("IsSneaking", ...) sit in a
 * table by name. Used only when every name and address is where we expect it. */
constexpr std::uintptr_t kObBase = 0x400000, kObPlayer = 0xB333C4, kObPlayerVtbl = 0xA73A0C;
constexpr std::uintptr_t kObGetValue = 0x65E030, kObGetBase = 0x5F1910, kObGetModifier = 0x65D270;

struct ObCheck
{
    const char* name;
    std::uintptr_t entry; /* in the script command table */
    std::uintptr_t fn;
};
enum ObCond
{
    OB_MENU, OB_DEAD, OB_SNEAK, OB_WEAPON, OB_SWIM, OB_HORSE, OB_CONDS
};
const ObCheck kObConds[OB_CONDS] = {
    {"MenuMode", 0xB0CE60, 0x4F4570},    {"GetDead", 0xB0CFF0, 0x4F4890},    {"IsSneaking", 0xB0F570, 0x4F8CF0},
    {"IsWeaponOut", 0xB0D888, 0x4F50C0}, {"IsSwimming", 0xB0E5A8, 0x4F56D0}, {"IsRidingHorse", 0xB0FBD8, 0x4F5CB0},
};

bool ObReady(const std::uint8_t* base)
{
    if((std::uintptr_t)base != kObBase)
        return false;
    std::uint32_t v = 0;
    if(!SafeRead((const void*)(kObPlayerVtbl + 0x284), &v, 4) || v != kObGetValue)
        return false;
    const struct
    {
        std::uintptr_t at;
        std::uint8_t sig[8];
    } code[] = {
        {kObGetValue, {0x83, 0xEC, 0x0C, 0x56, 0x57, 0x8B, 0x7C, 0x24}},
        {kObGetBase, {0x8B, 0x44, 0x24, 0x04, 0x50, 0xE8, 0xE6, 0x93}},
        {kObGetModifier, {0x51, 0xD9, 0xEE, 0x8B, 0x44, 0x24, 0x08, 0x83}},
    };
    for(const auto& c : code)
    {
        std::uint8_t cur[8]{};
        if(!SafeRead((const void*)c.at, cur, 8) || std::memcmp(cur, c.sig, 8) != 0)
            return false;
    }
    for(const ObCheck& c : kObConds)
    {
        std::uint32_t row[10]{};
        char name[16]{};
        const std::size_t n = std::strlen(c.name) + 1;
        if(!SafeRead((const void*)c.entry, row, sizeof(row)) || row[8] != c.fn
           || !SafeRead((const void*)(std::uintptr_t)row[0], name, n) || std::memcmp(name, c.name, n) != 0)
            return false;
    }
    return true;
}

struct ObSample
{
    int value[3];  /* health, magicka, stamina */
    float most[3]; /* what each bar is full at */
    bool cond[OB_CONDS];
    float pos[3];
    float facing; /* radians clockwise from north (+y) */
};

/** False when there is no player to read (main menu, loading). Main thread only. */
bool ObRead(ObSample& o)
{
    __try
    {
        void* player = *reinterpret_cast<void* const*>(kObPlayer);
        if(!player || *static_cast<const std::uintptr_t*>(player) != kObPlayerVtbl
           || !reinterpret_cast<const std::uint32_t*>(player)[0x58 / 4]) /* no AI state yet: not in the world */
            return false;
        for(int i = 0; i < 3; ++i)
        {
            const int av = 8 + i;
            o.value[i] = reinterpret_cast<int(__thiscall*)(void*, int)>(kObGetValue)(player, av);
            o.most[i] = (float)reinterpret_cast<int(__thiscall*)(void*, int)>(kObGetBase)(player, av)
                        + reinterpret_cast<float(__thiscall*)(void*, int, int)>(kObGetModifier)(player, 0, av);
        }
        for(int i = 0; i < OB_CONDS; ++i)
        {
            double res = 0.0;
            reinterpret_cast<bool(__cdecl*)(void*, void*, void*, double*)>(kObConds[i].fn)(player, nullptr, nullptr, &res);
            o.cond[i] = res != 0.0;
        }
        const float* p = reinterpret_cast<const float*>(static_cast<const std::uint8_t*>(player) + 0x2C);
        for(int i = 0; i < 3; ++i)
            o.pos[i] = p[i];
        o.facing = p[-1];
        return true;
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

struct ObState
{
    bool have = false;
    std::uint32_t last_ms = 0;
    int value[3]{};
    bool dead = false, sneak = false, tired = false, gallop = false, falling = false;
    int cast_step = 0; /* next step of the running spell sweep, 0 = none */
    std::uint32_t cast_ms = 0;
    std::uint32_t move_ms = 0, raw_ms = 0;
    float pos[3]{};
    float min_vz = 0.f;
} g_ob;

void ObSet(bool& state, bool want, const char* on, const char* off)
{
    if(state == want)
        return;
    state = want;
    Event(want ? on : off);
}

void ObStop()
{
    ObState& s = g_ob;
    ObSet(s.sneak, false, "sneak_start", "sneak_stop");
    ObSet(s.gallop, false, "gallop_start", "gallop_stop");
    ObSet(s.falling, false, "falling_start", "falling_stop");
    s.have = false;
    s.cast_step = 0;
}

void ObStep(const ObSample& o, std::uint32_t now)
{
    ObState& s = g_ob;
    char d[120]{};
    /* Menus, loading and a long gap start afresh: potions, a save or a new level
     * change the values without anything having happened to the player. */
    if(o.cond[OB_MENU] || o.most[0] < 1.f || (s.have && now - s.last_ms > 500))
    {
        ObStop();
        s.last_ms = now;
        if(o.cond[OB_MENU] || o.most[0] < 1.f)
            return;
    }
    s.last_ms = now;
    if(!s.have)
    {
        s.have = true;
        std::memcpy(s.value, o.value, sizeof(s.value));
        std::memcpy(s.pos, o.pos, sizeof(s.pos));
        s.move_ms = now;
        s.dead = o.cond[OB_DEAD];
        s.tired = true; /* no pulse for a bar that was already low */
        KIT_DETAIL(d, "health %d/%.0f magicka %d/%.0f stamina %d/%.0f", o.value[0], o.most[0], o.value[1],
                      o.most[1], o.value[2], o.most[2]);
        Raw(d);
        return;
    }
    const int hurt = s.value[0] - o.value[0], spent = s.value[1] - o.value[1], effort = s.value[2] - o.value[2];
    std::memcpy(s.value, o.value, sizeof(s.value));

    if(o.cond[OB_DEAD] || o.value[0] <= 0)
    {
        if(!s.dead)
        {
            ObStop();
            s.have = true;
            s.dead = true;
            Event("player_death");
        }
        return;
    }
    s.dead = false;

    /* A slow burn or poison takes a point at a time; a blow takes more at once. */
    const float part = (float)hurt / o.most[0];
    const bool hit = hurt >= 2 && part >= 0.015f;
    if(hit)
    {
        KIT_DETAIL(d, "health -%d of %.0f", hurt, o.most[0]);
        Event(part >= 0.25f ? "hit_severe" : part >= 0.10f ? "hit_double" : "hit_normal", d);
    }
    /* Swings and jumps cost stamina in one go; running only slows its return. */
    if(effort >= 4 && !hit)
    {
        KIT_DETAIL(d, "stamina -%d", effort);
        if(o.cond[OB_WEAPON])
            Event(effort >= 18 ? "swing_heavy" : "swing", d);
        else
            Raw(d);
    }
    if(spent >= 3)
    {
        KIT_DETAIL(d, "magicka -%d", spent);
        Event("cast_1", d);
        s.cast_step = 2;
        s.cast_ms = now;
    }
    else if(s.cast_step && now - s.cast_ms >= 110u * (std::uint32_t)(s.cast_step - 1))
    {
        Event(s.cast_step == 2 ? "cast_2" : "cast_3");
        s.cast_step = s.cast_step == 2 ? 3 : 0;
    }
    const float left = o.most[2] >= 1.f ? (float)o.value[2] / o.most[2] : 1.f;
    if(!s.tired && left < 0.35f)
    {
        s.tired = true;
        Event("tired");
    }
    else if(s.tired && left > 0.5f)
        s.tired = false;
    ObSet(s.sneak, o.cond[OB_SNEAK], "sneak_start", "sneak_stop");

    /* Movement, every 100 ms (about 21 units to a foot). */
    if(now - s.move_ms < 100)
        return;
    const float dt = (float)(now - s.move_ms) / 1000.f;
    const float dx = o.pos[0] - s.pos[0], dy = o.pos[1] - s.pos[1], dz = o.pos[2] - s.pos[2];
    std::memcpy(s.pos, o.pos, sizeof(s.pos));
    s.move_ms = now;
    const float hs = std::sqrt(dx * dx + dy * dy) / dt, vz = dz / dt;
    if(hs > 4000.f || std::fabs(vz) > 6000.f)
    {
        ObSet(s.falling, false, "falling_start", "falling_stop");
        return; /* through a door */
    }
    if(now - s.raw_ms >= 1000 && (hs > 50.f || std::fabs(vz) > 200.f))
    {
        s.raw_ms = now;
        KIT_DETAIL(d, "move hs %.0f vz %.0f horse %d swim %d", hs, vz, o.cond[OB_HORSE], o.cond[OB_SWIM]);
        Raw(d);
    }
    if(hs > 50.f)
        g_host->wind_from(std::atan2(dx, dy) - o.facing);
    ObSet(s.gallop, o.cond[OB_HORSE] && hs > (s.gallop ? 350.f : 450.f), "gallop_start", "gallop_stop");
    if(!s.falling)
    {
        s.min_vz = vz;
        ObSet(s.falling, vz < -600.f && !o.cond[OB_SWIM], "falling_start", "falling_stop");
    }
    else
    {
        s.min_vz = vz < s.min_vz ? vz : s.min_vz;
        if(vz > -150.f)
        {
            ObSet(s.falling, false, "falling_start", "falling_stop");
            if(!o.cond[OB_SWIM])
                Event(s.min_vz < -1200.f ? "landed_hard" : "landed");
        }
    }
}

BOOL CALLBACK ObWindow(HWND w, LPARAM out)
{
    DWORD pid = 0;
    const DWORD tid = GetWindowThreadProcessId(w, &pid);
    if(pid != GetCurrentProcessId() || !IsWindowVisible(w))
        return TRUE;
    *reinterpret_cast<DWORD*>(out) = tid;
    return FALSE;
}

void ObTick(std::uint32_t now)
{
    /* The game's functions are for its main thread, the one that owns the window. */
    static DWORD s_main = 0;
    if(!s_main)
        EnumWindows(&ObWindow, reinterpret_cast<LPARAM>(&s_main));
    if(!s_main || GetCurrentThreadId() != s_main)
        return;
    ObSample o{};
    if(ObRead(o))
        ObStep(o, now);
    else if(g_ob.have)
        ObStop();
}
} // namespace

AMBX_KIT_EXPORT
{
    static AmbxKit s_kit = {AMBX_KIT_API, "oblivion", nullptr, &ObTick, nullptr};
    if(!HostOk(host))
        return nullptr;
    s_kit.build = "1.2.0416";
    if(!ObReady(host->base))
        return nullptr;
    return &s_kit;
}
