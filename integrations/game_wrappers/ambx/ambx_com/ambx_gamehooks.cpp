// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Per-game event hooks for the winmm amBX shim.
 *
 * Philips lit a dozen games that had no amBX code through Gaming FXGen add-ons
 * (Fx0NN.dll): each one checked the game build, put small hooks at fixed spots
 * in the game's code that saved a value (health, ammo, a pointer), and turned
 * changes in those values into named events once a frame. This is our own
 * version of that idea: no Philips code or data, our own hook stubs and logic.
 *
 *  - Only an exe in the table below is looked at (one name check per game).
 *  - Every spot's bytes must match before anything is written; one wrong byte
 *    and the game is left alone (a different build).
 *  - Hooks go in on the first frame the game shows (after any exe wrapper such
 *    as Steam's has finished), from the render thread.
 *  - A stub runs the game's own instruction(s) first, then copies registers into
 *    our slots, then jumps back: the game sees no difference.
 *  - Stubs only save values. The one pointer read later (the player, for its
 *    position) is read under SEH.
 *
 * Oblivion needs no hooks: its values come from the game's own functions, called
 * from the game's main thread, and nothing in the game is written.
 *
 * Controller rumble (XInputSetState, caught in ambx_framehook.cpp) is played too:
 * it is the game's own timing for blasts, fly-overs and cutscenes. Medal of Honor
 * Airborne only runs that timeline with a controller plugged in; MohaPad runs it
 * without one. Its cutscenes are timed by camera shakes instead ("TruckExplode",
 * "Bullets_Over_the_C47", ...), which MohaShake turns into rumble and air.
 *
 * Events (and raw values for tuning) also go to the capture log.
 */
#include "ambx_gamehooks.h"

#include <windows.h>

#include "../../common/gw_capture_log.h"
#include "../cube/ambx_waveform.h"

#include <atomic>
#include <cmath>
#include <cwchar>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace AmbxGameHooks
{
namespace
{

/* ================================================================ slots */

constexpr int kSlots = 32;
/* Written by the stubs (game threads), read on the render thread. Aligned
 * dword stores are atomic on x86; a value one frame old is fine. */
alignas(4) volatile std::uint32_t g_slot[kSlots];

std::uint8_t* g_base = nullptr; /* the hooked game's image */

/* x86 register numbers as used in ModRM. */
enum Reg : std::uint8_t
{
    EAX = 0, ECX = 1, EDX = 2, EBX = 3, ESP = 4, EBP = 5, ESI = 6, EDI = 7,
};

/* The game's registers as pushad left them, for Op::Call callbacks. */
struct Regs
{
    std::uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
};
using CaptureFn = void (*)(const Regs* r);

enum class Op : std::uint8_t
{
    None = 0,
    Store,    /* slot = reg */
    Zero,     /* slot = 0 */
    Count,    /* ++slot */
    StoreSt0, /* slot = st(0) as float bits (fst, no pop) */
    StoreXmm, /* slot = low float of xmm<reg> (movss) */
    Call,     /* fn(&regs) on the game thread: keep it tiny, no FPU/SSE */
};

struct Capture
{
    Op op = Op::None;
    std::uint8_t reg = 0;
    std::uint8_t slot = 0;
    CaptureFn fn = nullptr;
};

struct Spot
{
    std::uint32_t rva;        /* in the game exe */
    std::uint8_t sig[12];     /* whole instructions that must be there */
    std::uint8_t len;         /* bytes moved into the stub (>= 5) */
    std::int8_t call_at;      /* offset of an E8/E9 rel32 inside sig, or -1 */
    Capture cap[3];
};

struct Game;
using TickFn = void (*)(const Game& g, std::uint32_t now_ms);

/* One build of one game. A game can have several entries (builds, or the
 * DX9 and DX10 exes); the first whose spots all match is used. */
struct Game
{
    const char* exe;   /* lower case */
    const char* name;  /* short name for the log */
    const char* build; /* which build these spots are for */
    Spot spots[10];
    int spot_count;
    TickFn tick;
    bool (*check)(const std::uint8_t* base) = nullptr; /* extra build check, for games without spots */
};

/* Games whose exe is encrypted on disk (SteamStub): we know where Philips
 * hooked but not the whole instructions there. The shim logs the bytes at
 * those spots once the game is running, so the table can be finished. */
struct Probe
{
    const char* exe;
    const char* name;
    int builds;
    int spots;
    const std::uint32_t* rvas; /* builds x spots */
};

/* ================================================================ effects */

/* Our own effects for the events: fan, rumble and short light accents in
 * the room. Played by the shim's light thread (ambx_framehook.cpp) via Mix().
 * Cells are the amBX compass: NW N NE / W C E / SW S SE (bits 0..8). */
constexpr std::uint16_t kAll = 0x1FF, kFront = 0x007, kSides = 0x028, kBack = 0x1C0;

enum class Part : std::uint8_t
{
    Fan,
    Rumble,
    Light,
};

struct FxPart
{
    Part kind;
    std::uint16_t cells;
    float level;
    std::uint32_t colour; /* Light: COLORREF 0x00BBGGRR */
    std::uint8_t wave;    /* Rumble: AmbxWave id */
    float speed;          /* Rumble */
    std::uint16_t attack_ms, hold_ms, release_ms;
    bool sustain;         /* held until the def's stop event */
};

struct FxDef
{
    const char* ev;
    const char* stop; /* event that releases sustained parts, or nullptr */
    FxPart parts[3];
    int count;
};

constexpr std::uint32_t kRed = 0x000018FF, kMuzzle = 0x0060C8FF, kGold = 0x0000B4FF, kEagle = 0x00D07020,
                        kMagic = 0x00FF5A78;

const FxDef kFx[] = {
    /* MOHA weapons */
    {"fire_rifle", nullptr,
     {{Part::Rumble, kAll, 0.85f, 0, AmbxWave::Shot, 0.3f, 0, 120, 150, false},
      {Part::Light, kFront, 0.7f, kMuzzle, 0, 0, 0, 40, 160, false}}, 2},
    {"fire_pistol", nullptr,
     {{Part::Rumble, kAll, 0.7f, 0, AmbxWave::Shot, 0.3f, 0, 100, 120, false},
      {Part::Light, kFront, 0.55f, kMuzzle, 0, 0, 0, 30, 130, false}}, 2},
    {"fire_submachinegun", nullptr,
     {{Part::Rumble, kAll, 0.75f, 0, AmbxWave::Shot, 0.3f, 0, 90, 90, false},
      {Part::Light, kFront, 0.5f, kMuzzle, 0, 0, 0, 25, 90, false}}, 2},
    {"fire_mounted_machinegun", nullptr,
     {{Part::Rumble, kAll, 0.85f, 0, AmbxWave::Shot, 0.3f, 0, 90, 100, false},
      {Part::Light, kFront, 0.6f, kMuzzle, 0, 0, 0, 30, 100, false}}, 2},
    {"fire_shotgun", nullptr,
     {{Part::Rumble, kAll, 1.0f, 0, AmbxWave::Hard, 0.3f, 0, 180, 250, false},
      {Part::Light, kFront, 0.9f, kMuzzle, 0, 0, 0, 50, 220, false}}, 2},
    {"fire_weapon", nullptr,
     {{Part::Rumble, kAll, 0.8f, 0, AmbxWave::Shot, 0.3f, 0, 110, 140, false},
      {Part::Light, kFront, 0.6f, kMuzzle, 0, 0, 0, 40, 150, false}}, 2},
    {"fire_grenade_launcher", nullptr,
     {{Part::Rumble, kAll, 0.95f, 0, AmbxWave::Thud, 0.3f, 0, 160, 250, false},
      {Part::Light, kFront, 0.7f, kMuzzle, 0, 0, 0, 40, 200, false}}, 2},
    /* hits (MOHA and AC) */
    {"hit_normal", nullptr,
     {{Part::Rumble, kAll, 0.85f, 0, AmbxWave::Hit, 0.3f, 0, 200, 250, false},
      {Part::Light, kAll, 0.6f, kRed, 0, 0, 0, 80, 300, false}}, 2},
    {"hit_double", nullptr,
     {{Part::Rumble, kAll, 1.0f, 0, AmbxWave::Hit, 0.3f, 0, 260, 300, false},
      {Part::Light, kAll, 0.8f, kRed, 0, 0, 0, 100, 400, false}}, 2},
    {"hit_severe", nullptr,
     {{Part::Rumble, kAll, 1.0f, 0, AmbxWave::Explosion, 0.3f, 0, 400, 500, false},
      {Part::Light, kAll, 1.0f, kRed, 0, 0, 0, 120, 600, false},
      {Part::Fan, kAll, 0.5f, 0, 0, 0, 0, 200, 600, false}}, 3},
    {"weapon_upgrade", nullptr,
     {{Part::Light, kAll, 0.8f, kGold, 0, 0, 200, 300, 700, false},
      {Part::Rumble, kAll, 0.6f, 0, AmbxWave::Soft, 0.4f, 0, 200, 250, false}}, 2},
    /* MOHA movement */
    {"parachute_jump_start", "parachute_jump_stop",
     {{Part::Fan, kAll, 1.0f, 0, 0, 0, 800, 0, 1500, true},
      {Part::Rumble, kAll, 0.35f, 0, AmbxWave::Road, 0.3f, 500, 0, 600, true}}, 2},
    {"jump", nullptr,
     {{Part::Fan, kAll, 0.45f, 0, 0, 0, 100, 150, 350, false}}, 1},
    {"landed_hard", nullptr,
     {{Part::Rumble, kAll, 0.95f, 0, AmbxWave::Thud, 0.3f, 0, 200, 250, false},
      {Part::Light, kAll, 0.35f, 0x00000000, 0, 0, 0, 80, 250, false}}, 2},
    {"player_death", nullptr,
     {{Part::Rumble, kAll, 1.0f, 0, AmbxWave::Explosion, 0.3f, 0, 400, 800, false},
      {Part::Light, kAll, 1.0f, kRed, 0, 0, 0, 400, 2000, false},
      {Part::Fan, kAll, 0.3f, 0, 0, 0, 0, 200, 1200, false}}, 3},
    {"parachute_jump_stop", nullptr,
     {{Part::Rumble, kAll, 0.95f, 0, AmbxWave::Thud, 0.3f, 0, 160, 250, false}}, 1},
    {"flying_start", "flying_stop",
     {{Part::Fan, kAll, 0.7f, 0, 0, 0, 1000, 0, 1500, true},
      {Part::Rumble, kAll, 0.35f, 0, AmbxWave::Road, 0.5f, 1000, 0, 1500, true}}, 2},
    {"sprint_start", "sprint_stop",
     {{Part::Fan, kAll, 0.35f, 0, 0, 0, 600, 0, 800, true}}, 1},
    /* Assassin's Creed */
    {"throw_knife", nullptr,
     {{Part::Rumble, kAll, 0.35f, 0, AmbxWave::Shot, 0.3f, 0, 40, 80, false}}, 1},
    {"punch", nullptr,
     {{Part::Rumble, kAll, 0.5f, 0, AmbxWave::Hit, 0.3f, 0, 60, 120, false}}, 1},
    {"sword_attack", nullptr,
     {{Part::Rumble, kAll, 0.45f, 0, AmbxWave::Hard, 0.3f, 0, 60, 120, false}}, 1},
    {"assassinate", nullptr,
     {{Part::Rumble, kAll, 0.9f, 0, AmbxWave::Hard, 0.3f, 0, 150, 300, false},
      {Part::Light, kAll, 0.6f, kRed, 0, 0, 0, 120, 500, false}}, 2},
    {"eagle_vision_start", "eagle_vision_stop",
     {{Part::Light, kAll, 0.55f, kEagle, 0, 0, 300, 0, 400, true}}, 1},
    {"leap_of_faith_start", "leap_of_faith_stop",
     {{Part::Fan, kAll, 1.0f, 0, 0, 0, 400, 0, 600, true}}, 1},
    {"landed", nullptr,
     {{Part::Rumble, kAll, 0.7f, 0, AmbxWave::Thud, 0.3f, 0, 120, 180, false}}, 1},
    {"sprinting_start", "sprinting_stop",
     {{Part::Fan, kAll, 0.3f, 0, 0, 0, 600, 0, 800, true}}, 1},
    /* Oblivion. A spell gathers behind you and leaves to the front, in three steps. */
    {"swing", nullptr,
     {{Part::Rumble, kAll, 0.45f, 0, AmbxWave::Hard, 0.3f, 0, 70, 130, false}}, 1},
    {"swing_heavy", nullptr,
     {{Part::Rumble, kAll, 0.8f, 0, AmbxWave::Hard, 0.3f, 0, 130, 220, false}}, 1},
    {"cast_1", nullptr,
     {{Part::Light, kBack, 0.8f, kMagic, 0, 0, 40, 60, 260, false},
      {Part::Fan, kAll, 0.6f, 0, 0, 0, 100, 350, 600, false},
      {Part::Rumble, kAll, 0.35f, 0, AmbxWave::Soft, 0.4f, 0, 200, 150, false}}, 3},
    {"cast_2", nullptr,
     {{Part::Light, kSides, 0.85f, kMagic, 0, 0, 40, 60, 280, false}}, 1},
    {"cast_3", nullptr,
     {{Part::Light, kFront, 1.0f, kMagic, 0, 0, 40, 100, 450, false},
      {Part::Rumble, kAll, 0.6f, 0, AmbxWave::Hit, 0.4f, 0, 90, 160, false}}, 2},
    {"tired", nullptr,
     {{Part::Rumble, kAll, 0.35f, 0, AmbxWave::Soft, 0.2f, 0, 350, 350, false}}, 1},
    {"sneak_start", "sneak_stop",
     {{Part::Light, kAll, 0.55f, 0x00000000, 0, 0, 500, 0, 500, true}}, 1},
    {"gallop_start", "gallop_stop",
     {{Part::Fan, kAll, 0.55f, 0, 0, 0, 700, 0, 900, true},
      {Part::Rumble, kAll, 0.3f, 0, AmbxWave::Road, 0.4f, 300, 0, 300, true}}, 2},
    {"falling_start", "falling_stop",
     {{Part::Fan, kAll, 0.8f, 0, 0, 0, 500, 0, 400, true}}, 1},
};

struct Voice
{
    const FxDef* def = nullptr;
    const FxPart* part = nullptr;
    std::uint32_t start = 0, released = 0;
    float rel_from = 0.f;
};

constexpr int kVoices = 48;
Voice g_voice[kVoices];
SRWLOCK g_fx_lock = SRWLOCK_INIT;

float Envelope(const Voice& v, std::uint32_t now, bool* done)
{
    const FxPart& p = *v.part;
    *done = false;
    if(v.released)
    {
        const float t = (float)(now - v.released) / (float)(p.release_ms ? p.release_ms : 1);
        if(t >= 1.f)
            *done = true;
        return t >= 1.f ? 0.f : v.rel_from * (1.f - t);
    }
    const std::uint32_t t = now - v.start;
    if(t < p.attack_ms)
        return (float)t / (float)p.attack_ms;
    if(p.sustain || t < (std::uint32_t)p.attack_ms + p.hold_ms)
        return 1.f;
    const float r = (float)(t - p.attack_ms - p.hold_ms) / (float)(p.release_ms ? p.release_ms : 1);
    if(r >= 1.f)
        *done = true;
    return r >= 1.f ? 0.f : 1.f - r;
}

void FxTrigger(const char* ev)
{
    const std::uint32_t now = GetTickCount();
    AcquireSRWLockExclusive(&g_fx_lock);
    /* Release what this event stops. */
    for(Voice& v : g_voice)
        if(v.def && v.def->stop && !v.released && std::strcmp(v.def->stop, ev) == 0)
        {
            bool done;
            v.rel_from = Envelope(v, now, &done);
            v.released = now;
        }
    for(const FxDef& d : kFx)
    {
        if(std::strcmp(d.ev, ev) != 0)
            continue;
        for(int i = 0; i < d.count; ++i)
        {
            const FxPart* part = &d.parts[i];
            /* The same part playing again (rapid fire) restarts its own voice;
             * a held part already running is left alone. */
            Voice* slot = nullptr;
            for(Voice& v : g_voice)
                if(v.part == part && (!part->sustain || !v.released))
                    slot = &v;
            if(slot && part->sustain)
                continue;
            if(!slot)
                for(Voice& v : g_voice)
                    if(!v.def)
                    {
                        slot = &v;
                        break;
                    }
            if(!slot) /* all busy: take the oldest short one, never a held one */
                for(Voice& v : g_voice)
                    if(!v.part->sustain && (!slot || now - v.start > now - slot->start))
                        slot = &v;
            if(!slot)
                continue;
            *slot = Voice{&d, &d.parts[i], now, 0, 0.f};
        }
        break;
    }
    ReleaseSRWLockExclusive(&g_fx_lock);
}

/** Now, never 0 (0 = not yet). */
std::uint32_t Stamp()
{
    const std::uint32_t t = GetTickCount();
    return t ? t : 1u;
}

/** Milliseconds from a stamp to `now`; one the other thread set just after `now` was
 *  read counts as this moment, not as 49 days ago. */
std::uint32_t Since(std::uint32_t now, std::uint32_t stamp)
{
    const auto d = (std::int32_t)(now - stamp);
    return d > 0 ? (std::uint32_t)d : 0u;
}

/* ================================================================ controller rumble */

std::atomic<std::uint32_t> g_pad[4]{};    /* left motor << 16 | right motor */
std::atomic<std::uint32_t> g_pad_ms{0};   /* last time the game set one */
std::atomic<std::uint32_t> g_frame_ms{0}; /* last frame the game showed */

/** 0..1 now. A motor left on counts for 5 s at most, and not while the game is
 *  minimised or stuck: a real controller would go on, but nobody holds this one. */
float PadLevel(std::uint32_t now)
{
    if(Since(now, g_pad_ms.load()) > 5000 || Since(now, g_frame_ms.load()) > 1000)
        return 0.f;
    float best = 0.f;
    for(const auto& p : g_pad)
    {
        const std::uint32_t v = p.load();
        const float left = (float)(v >> 16) / 65535.f, right = 0.75f * (float)(v & 0xFFFF) / 65535.f;
        best = left > best ? left : best;
        best = right > best ? right : best;
    }
    return best < 0.03f ? 0.f : best;
}

/* ================================================================ wind direction */

/* Where the air of the player's own movement comes from: radians from the way they
 * look, 0 = in the face, + = from the right. Games that know it set it; others leave
 * it and get all fans. */
std::atomic<float> g_wind_angle{0.f};
std::atomic<std::uint32_t> g_wind_ms{0};

void WindFrom(float angle)
{
    g_wind_angle = angle;
    g_wind_ms = Stamp();
}

/** Share of a compass cell's fan in wind from `angle`; the centre has none of its own. */
float WindShare(float angle, int c)
{
    static const float kCell[9] = {-0.785f, 0.f, 0.785f, -1.571f, 0.f, 1.571f, -2.356f, 3.142f, 2.356f};
    const float k = c == 4 ? 0.f : std::cos(angle - kCell[c]);
    return k > 0.f ? k : 0.f;
}

/** Events whose fan is the player's own speed. Falling, planes and parachutes blow
 *  from everywhere. */
bool IsRunWind(const char* ev)
{
    return std::strcmp(ev, "sprint_start") == 0 || std::strcmp(ev, "sprinting_start") == 0
           || std::strcmp(ev, "gallop_start") == 0;
}

/* ================================================================ hit direction */

/* Where the last hit came from: radians, 0 = ahead, + = to the right. */
std::atomic<float> g_hit_angle{0.f};
std::atomic<std::uint32_t> g_hit_ms{0};
/* How far and how high the shooter was, when known (metres; radians, + = above). */
std::atomic<float> g_hit_metres{-1.f};
std::atomic<float> g_hit_rise{0.f};

/** The feel of the last hit, `ms` after it: times its rumble. Mid range is the plain
 *  hit. From far off: a short light crack. From behind: a double knock. */
float HitFeel(std::uint32_t ms)
{
    float k = 1.f;
    const float metres = g_hit_metres.load();
    if(metres > 15.f)
    {
        const float distant = metres >= 45.f ? 1.f : (metres - 15.f) / 30.f;
        const float crack = ms < 90 ? 0.65f : ms < 220 ? 0.65f - 0.45f * (float)(ms - 90) / 130.f : 0.2f;
        k = 1.f + (crack - 1.f) * distant;
    }
    if(std::cos(g_hit_angle.load()) < -0.5f && ms >= 120 && ms < 210)
        k *= 0.1f; /* the gap between the two knocks */
    return k;
}

/** A close shot shoves: rumble held on after the hit itself, 0..1. */
float HitPush(std::uint32_t ms)
{
    const float metres = g_hit_metres.load();
    if(metres < 0.f || metres >= 8.f || !g_hit_ms.load() || ms >= 700)
        return 0.f;
    const float near_by = metres <= 4.f ? 1.f : (8.f - metres) / 4.f;
    return near_by * (ms < 450 ? 0.85f : 0.85f * (float)(700 - ms) / 250.f);
}

/** Light of the last hit on a layer (0 top, 1 middle, 2 bottom): level shots light all
 *  three; one from above falls from the ceiling down, one from below climbs. */
float HitLayer(int layer, std::uint32_t ms)
{
    const float rise = g_hit_rise.load();
    if(std::fabs(rise) < 0.21f) /* 12 degrees */
        return 1.f;
    const int step = rise > 0.f ? layer : 2 - layer;
    static const float kLevel[3] = {1.f, 0.6f, 0.3f};
    return ms >= (std::uint32_t)step * 70u ? kLevel[step] : 0.f;
}

/** How much of a hit from `angle` the left and right rumbler play: both for one from
 *  ahead or behind, one alone for one clearly from the side. */
void HitSides(float angle, float* left, float* right)
{
    const float side = std::sin(angle);
    const float l = 1.f - 1.6f * (side > 0.f ? side : 0.f), r = 1.f + 1.6f * (side < 0.f ? side : 0.f);
    *left = l > 0.f ? l : 0.f;
    *right = r > 0.f ? r : 0.f;
}

const char* HitName(float angle)
{
    static const char* const k[8] = {"ahead", "ahead right", "right", "behind right", "behind", "behind left", "left", "ahead left"};
    return k[((int)std::lround(angle / 0.7854f) + 8) & 7];
}

/** Light of a hit from `angle` on compass cell c: full towards it, a trace opposite. */
float HitGlow(float angle, int c)
{
    static const float kCell[9] = {-0.785f, 0.f, 0.785f, -1.571f, 0.f, 1.571f, -2.356f, 3.142f, 2.356f};
    if(c == 4)
        return 0.4f;
    const float k = std::cos(angle - kCell[c]);
    return k > 0.1f ? k : 0.1f;
}

/* ================================================================ camera shake */

/* Shakes the game is playing, added up per frame by a hook (1.0 = its default shake),
 * for the left and right rumbler. */
enum ShakeOf
{
    SHAKE_LEFT, SHAKE_RIGHT, SHAKE_HIT_LEFT, SHAKE_HIT_RIGHT, SHAKES
};
std::atomic<std::uint32_t> g_shake_sum[SHAKES]{}; /* thousandths, since the last frame */
std::atomic<float> g_shake[SHAKES]{};             /* rumble 0..1 */
std::atomic<float> g_shake_air{0.f};       /* fan 0..1 */

/** Once per frame: what the shakes of this frame feel like. */
void ShakeFrame(std::uint32_t now, const char* game)
{
    static std::uint32_t s_last = 0;
    const float dt = now - s_last < 200 ? (float)(now - s_last) / 1000.f : 0.2f;
    s_last = now;
    float most = 0.f, scenery = 0.f;
    for(int side = 0; side < SHAKES; ++side)
    {
        const float sum = (float)g_shake_sum[side].exchange(0) / 1000.f;
        /* The cues run from 0.1 (a truck idling) to 3 (a gate blown up): the root
         * keeps the small ones noticeable and the big ones at full. */
        float want = 0.58f * std::sqrt(sum);
        want = want > 1.f ? 1.f : want < 0.06f ? 0.f : want;
        const float was = g_shake[side].load();
        /* A frame that ran no game step must not chop the rumble up. */
        const float down = was - dt * 4.f;
        g_shake[side] = want > down ? want : down > 0.f ? down : 0.f;
        most = want > most ? want : most;
        scenery = side <= SHAKE_RIGHT && want > scenery ? want : scenery;
    }
    static bool s_on = false;
    if(most > 0.f && !s_on)
    {
        char d[80];
        std::snprintf(d, sizeof(d), "%s rumble %.2f", game, most);
        GwCapture::LogApiAlways("game.shake", d);
    }
    s_on = false;
    for(const auto& s : g_shake)
        s_on = s_on || s.load() > 0.f;
    /* A blast moves air; an idling engine does not. Fans are slow, so let it hang on. */
    float air = (scenery - 0.5f) * 1.6f; /* a bullet is not a blast */
    air = air > 0.8f ? 0.8f : air;
    const float left = g_shake_air.load() - dt * 0.9f;
    g_shake_air = air > left ? air : left > 0.f ? left : 0.f;
}

/* ================================================================ timed scenes */

/* A scene we wrote cues for: rumble left / right and fan, against its own clock. */
struct SceneKey
{
    float at, left, right, fan;
};

/* What the running scene wants now; the light thread eases towards it, and lets go
 * when no one has renewed it for a moment (skipped, paused, over). */
std::atomic<float> g_scene_left{0.f}, g_scene_right{0.f}, g_scene_fan{0.f};
std::atomic<std::uint32_t> g_scene_ms{0};

template<int N> void PlayScene(const SceneKey (&keys)[N], float at)
{
    SceneKey k = keys[0];
    if(at >= keys[N - 1].at)
        k = keys[N - 1];
    else
        for(int i = 1; i < N; ++i)
            if(at < keys[i].at)
            {
                const SceneKey &a = keys[i - 1], &b = keys[i];
                float t = (at - a.at) / (b.at - a.at);
                t = t < 0.f ? 0.f : t;
                k = SceneKey{at, a.left + (b.left - a.left) * t, a.right + (b.right - a.right) * t,
                             a.fan + (b.fan - a.fan) * t};
                break;
            }
    g_scene_left = k.left;
    g_scene_right = k.right;
    g_scene_fan = k.fan;
    g_scene_ms = GetTickCount();
}

/* ================================================================ log */

void Event(const Game& g, const char* ev, const char* detail = nullptr)
{
    char d[200];
    if(detail)
        std::snprintf(d, sizeof(d), "%s %s (%s)", g.name, ev, detail);
    else
        std::snprintf(d, sizeof(d), "%s %s", g.name, ev);
    GwCapture::LogApiAlways("game.event", d);
    FxTrigger(ev);
}

/* Raw values for working out thresholds; same log, own tag. */
void Raw(const Game& g, const char* what)
{
    char d[200];
    std::snprintf(d, sizeof(d), "%s %s", g.name, what);
    GwCapture::LogApiAlways("game.raw", d);
}

float SlotFloat(int i)
{
    const std::uint32_t u = g_slot[i];
    float f;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

/* Copy n bytes from a game pointer; false if it is not readable any more. */
bool SafeRead(const void* p, void* out, std::size_t n)
{
    __try
    {
        std::memcpy(out, p, n);
        return true;
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

/* Game-thread copy without memcpy (which may use SSE registers the game
 * still holds values in). */
bool SafeCopyDwords(const void* p, volatile std::uint32_t* out, int n)
{
    __try
    {
        const volatile std::uint32_t* s = static_cast<const volatile std::uint32_t*>(p);
        for(int i = 0; i < n; ++i)
            out[i] = s[i];
        return true;
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

/* ================================================================ Medal of Honor Airborne */

/* Spots and meanings found by reading what Philips' Fx006 hooked (see
 * dev/Documentation/MOHA_FX006_HOOKS.md). Steam build: base 0x10900000,
 * PE stamp 1203759352. */
enum MohaSlot : std::uint8_t
{
    M_HEALTH = 0,   /* player health (0 = dead) */
    M_PAWN = 1,     /* player pawn, 0 = none */
    M_PAWN_HP = 2,  /* health written with the pawn (0 = none) */
    M_AMMO = 3,     /* ammo in the current weapon */
    M_WEAPON = 4,   /* weapon instance */
    M_WTYPE = 5,    /* weapon type 0..10 */
    M_XP = 6,       /* weapon XP (float) */
};

struct MohaState
{
    bool init = false;
    std::uint32_t health = 0;
    std::uint32_t weapon = 0xFFFFFFFFu;
    std::int32_t ammo = -1;
    long xp_level = -1;
    std::uint32_t move_ms = 0;
    float pos[3]{};
    bool have_pos = false;
    bool chute = false;
    bool flying = false;
    int fall = 0;   /* 100 ms steps falling steadily (parachute without Philips' height test) */
    bool air = false;      /* jumped or falling */
    float min_vz = 0.f;    /* fastest fall while in the air */
    int sprint = 0; /* >0 sprinting, counts up to 2 / down to -1 */
    std::uint32_t raw_ms = 0;
} g_moha;

/* The hooks above learn the player only when the health is written, which is the
 * first hit: far too late for the jump out of the plane. So look the player up each
 * frame the way the game does: engine -> first local player -> controller -> pawn. */
void MohaFindPlayer(const Game& g)
{
    constexpr std::uint32_t kEngine = 0xDDD964, kPawnClass = 0xC71C60; /* rva: engine pointer, player pawn's v-table */
    const auto base = (std::uintptr_t)g_base;
    const auto at = [](std::uintptr_t p, std::uint32_t* out) { return p && SafeRead((const void*)p, out, 4) && *out; };
    std::uint32_t engine, players, player, controller, pawn, cls, health;
    if(!at(base + kEngine, &engine) || !at(engine + 0x2A8, &players) /* how many */
       || !at(engine + 0x2A4, &players) || !at(players, &player) || !at(player + 0x40, &controller)
       || !at(controller + 0x1E0, &pawn) || !at(pawn, &cls) || cls != base + kPawnClass
       || !SafeRead((const void*)((std::uintptr_t)pawn + 0x2D0), &health, 4))
        return; /* menu, loading, or at a turret: keep what the hooks know */
    if(g_slot[M_PAWN] != pawn)
    {
        char d[64];
        std::snprintf(d, sizeof(d), "player %08X health %u", pawn, health);
        Raw(g, d);
    }
    g_slot[M_PAWN] = pawn;
    g_slot[M_PAWN_HP] = g_slot[M_HEALTH] = health;
}

/* After a hit: where the shooter stands. Pawn: position +0xE8, facing +0xF4 (pitch, yaw,
 * roll; 65536 = a full turn), who hit it last +0x390 (a controller, its pawn at +0x1E0).
 * That note can be about an older hit, so it must agree with the shake's direction. */
void MohaShooter(const Game& g)
{
    static std::uint32_t s_done = 0;
    const std::uint32_t hit = g_hit_ms.load();
    if(!hit || hit == s_done)
        return;
    s_done = hit;
    constexpr float kUnitsPerMetre = 100.f; /* a sprint is 600 a second */
    const std::uintptr_t me = g_slot[M_PAWN];
    std::uint32_t by = 0, shooter = 0;
    float a[3], b[3];
    std::int32_t yaw = 0;
    char d[96];
    const float angle = g_hit_angle.load();
    if(me && SafeRead((const void*)(me + 0x390), &by, 4) && by && SafeRead((const void*)((std::uintptr_t)by + 0x1E0), &shooter, 4)
       && shooter && shooter != me && SafeRead((const void*)(me + 0xE8), a, 12) && SafeRead((const void*)(me + 0xF8), &yaw, 4)
       && SafeRead((const void*)((std::uintptr_t)shooter + 0xE8), b, 12))
    {
        const float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
        const float flat = std::sqrt(dx * dx + dy * dy);
        const float off = std::atan2(dy, dx) - (float)(yaw & 0xFFFF) * 6.2831853f / 65536.f - angle;
        if(flat > 1.f && flat < 200000.f && std::cos(off) > 0.8f) /* within 37 degrees */
        {
            g_hit_metres = std::sqrt(flat * flat + dz * dz) / kUnitsPerMetre;
            g_hit_rise = std::atan2(dz, flat);
            std::snprintf(d, sizeof(d), "%s, %.0f m, %+.0f deg up", HitName(angle), g_hit_metres.load(), g_hit_rise.load() * 57.2958f);
            GwCapture::LogApiAlways("game.hit_from", d);
            return;
        }
    }
    std::snprintf(d, sizeof(d), "%s, distance unknown", HitName(angle));
    GwCapture::LogApiAlways("game.hit_from", d);
    (void)g;
}

/* In the game's controller loop, just before it skips a controller that is not
 * plugged in: `cmp [esp+18h],0`. [esp+20h] = controller, [esp+1ECh] = frame time,
 * [ebp+38h] = the view. For the first controller we do what the game does for one
 * that is there: get its force-feedback manager and let it play on. That ends in
 * XInputSetState, which we hear, and which does nothing without a controller. */
void MohaPad(const Regs* r)
{
    __try
    {
        const auto* sp = reinterpret_cast<const std::uint32_t*>((std::uintptr_t)r->esp + 4); /* past our pushfd */
        if(sp[0x18 / 4] != 0 || sp[0x20 / 4] != 0)
            return;
        void* view = *reinterpret_cast<void* const*>((std::uintptr_t)r->ebp + 0x38);
        if(!view)
            return;
        void* const* vt = *static_cast<void* const* const*>(view);
        void* manager = reinterpret_cast<void*(__thiscall*)(void*, int)>(vt[0x24 / 4])(view, 0);
        if(!manager)
            return;
        float dt;
        std::memcpy(&dt, &sp[0x1EC / 4], 4);
        if(!(dt > 0.f && dt < 1.f))
            return;
        vt = *static_cast<void* const* const*>(manager);
        reinterpret_cast<void(__thiscall*)(void*, int, float)>(vt[0x114 / 4])(manager, 0, dt);
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

/* Start of the function that plays one camera shake for one frame:
 * `push ebp; mov ebp,esp; and esp,-16`, the shake at [ebp+0Ch]. Every shake comes
 * through here: hits, free fall, the parachute, turrets, and the ones the level
 * designers placed in cutscenes. */
void MohaShake(const Regs* r)
{
    float v[15]; /* time left, length, turn x3, 7 others, shift x3 */
    static_assert(sizeof(v) == 0x3C, "shake layout");
    __try
    {
        const auto* s = *reinterpret_cast<const float* const*>((std::uintptr_t)r->ebp + 0x0C);
        for(int i = 0; i < 15; ++i)
            v[i] = s[i];
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        return;
    }
    if(!(v[0] > 0.f) || !(v[1] > 0.f))
        return;
    float t = v[0] / v[1];
    t = t > 1.f ? 1.f : t;
    const float turn = std::sqrt(v[2] * v[2] + v[3] * v[3] + v[4] * v[4]) / 245.f;        /* default 100 100 200 */
    const float shift = std::sqrt(v[12] * v[12] + v[13] * v[13] + v[14] * v[14]) / 5.83f; /* default 0 3 5 */
    const float s = (turn > shift ? turn : shift) * t * t * (3.f - 2.f * t); /* the game's own fade-out */
    if(!(s > 0.f && s < 1000.f))
        return;
    /* A hit shakes the view away from the shooter: nod = cos, tilt = sin of the angle
     * to them, seen from where the player looks, and nothing else. */
    float left = 1.f, right = 1.f;
    const bool hit = v[3] == 0.f && shift == 0.f && (v[2] != 0.f || v[4] != 0.f);
    if(hit)
    {
        const float angle = std::atan2(v[4], v[2]);
        HitSides(angle, &left, &right);
        if(v[0] >= v[1] * 0.999f) /* just started */
        {
            g_hit_angle = angle;
            g_hit_metres = -1.f; /* MohaShooter fills these in at the end of the frame */
            g_hit_rise = 0.f;
            g_hit_ms = Stamp();
        }
    }
    /* The level is the root of this sum, so the share has to go in squared. */
    g_shake_sum[hit ? SHAKE_HIT_LEFT : SHAKE_LEFT] += (std::uint32_t)(s * 1000.f * left * left);
    g_shake_sum[hit ? SHAKE_HIT_RIGHT : SHAKE_RIGHT] += (std::uint32_t)(s * 1000.f * right * right);
}

/* The EA logo (seconds into MOHA_Shell_EAID.vp6): C-47s pass low over the emblem at
 * 8.3 and 9.4, a parachute sweeps by at 12.3, the camera flies through it at 16. */
const SceneKey kMohaLogo[] = {
    {6.75f, 0.00f, 0.00f, 0.00f}, {7.50f, 0.20f, 0.16f, 0.15f}, {8.25f, 0.50f, 0.42f, 0.60f},
    {8.80f, 0.48f, 0.55f, 0.80f}, {9.25f, 0.34f, 0.45f, 0.70f}, {9.50f, 0.42f, 0.55f, 0.70f},
    {10.0f, 0.18f, 0.22f, 0.40f}, {10.6f, 0.30f, 0.30f, 0.30f}, {11.8f, 0.22f, 0.22f, 0.30f},
    {12.25f, 0.65f, 0.65f, 0.70f}, {12.8f, 0.28f, 0.28f, 0.50f}, {13.6f, 0.14f, 0.14f, 0.20f},
    {15.0f, 0.12f, 0.12f, 0.10f}, {15.5f, 0.38f, 0.38f, 0.40f}, {16.1f, 0.75f, 0.75f, 0.90f},
    {16.5f, 0.60f, 0.60f, 0.80f}, {17.2f, 0.10f, 0.10f, 0.30f}, {17.6f, 0.00f, 0.00f, 0.00f},
};

/* The menu's "Initial Logo Reveal": C-47s slide in and settle one by one (bottom at
 * 3.8 s, right 5.3, left 6.4, the one with the logo about 7), then hang there. The
 * hovering loop after it stays quiet: people leave a menu open. */
const SceneKey kMohaReveal[] = {
    {0.0f, 0.10f, 0.10f, 0.20f}, {1.2f, 0.24f, 0.26f, 0.50f}, {3.8f, 0.38f, 0.44f, 0.60f},
    {5.3f, 0.46f, 0.50f, 0.70f}, {6.4f, 0.50f, 0.36f, 0.70f}, {7.2f, 0.32f, 0.26f, 0.45f},
    {8.4f, 0.14f, 0.12f, 0.20f}, {10.f, 0.00f, 0.00f, 0.00f},
};

std::atomic<bool> g_moha_menu{false}; /* the menu scene has run: the logo is over */

/* Start of the function that moves a playing Matinee animation on by one frame:
 * `mov eax,fs:[0]`, the animation in ecx. +100h flags (2 playing, 4 paused), +118h
 * position, +12Ch its data: +90h length, +9Ch number of groups. The reveal is the
 * only 10-second one with 13 groups (menu, and the same scene after a mission). */
void MohaAnimation(const Regs* r)
{
    float at, length;
    std::uint32_t groups;
    __try
    {
        const auto* anim = reinterpret_cast<const std::uint8_t*>((std::uintptr_t)r->ecx);
        const std::uint32_t flags = *reinterpret_cast<const std::uint32_t*>(anim + 0x100);
        const auto* data = *reinterpret_cast<const std::uint8_t* const*>(anim + 0x12C);
        if((flags & 6) != 2 || !data)
            return;
        at = *reinterpret_cast<const float*>(anim + 0x118);
        length = *reinterpret_cast<const float*>(data + 0x90);
        groups = *reinterpret_cast<const std::uint32_t*>(data + 0x9C);
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
        return;
    }
    if(length != 10.f || groups != 13 || !(at >= 0.f && at <= length))
        return;
    g_moha_menu = true;
    if(GetTickCount() - g_scene_ms.load() > 1000)
        GwCapture::LogApiAlways("game.scene", "moha menu: the planes slide in");
    PlayScene(kMohaReveal, at);
}

/* The logo is a video and tells us nothing, so follow the picture: the legal text
 * stands for 6 s, then black, then the logo fades in. Once per start. */
void MohaPicture(float brightness, std::uint32_t now)
{
    static std::uint32_t s_lit = 0, s_black = 0, s_start = 0;
    static bool s_over = false;
    constexpr float kFadeIn = 6.85f; /* where in the video the black ends */
    if(s_over)
        return;
    const bool black = brightness < 0.012f;
    if(g_moha_menu.load())
    {
        s_over = true;
        return;
    }
    if(!black)
        s_lit = s_lit ? s_lit : now;
    if(s_start)
    {
        const float at = kFadeIn + (float)(now - s_start) / 1000.f;
        s_black = black ? (s_black ? s_black : now) : 0;
        /* Skipped: black where the video is not. */
        if(at > 17.6f || (at < 15.8f && s_black && now - s_black > 400))
            s_over = true;
        else
            PlayScene(kMohaLogo, at);
        return;
    }
    if(black)
    {
        if(!s_black)
            s_black = now;
        return;
    }
    if(s_black && now - s_black >= 250 && (std::int32_t)(s_black - s_lit) >= 3000)
    {
        s_start = now;
        GwCapture::LogApiAlways("game.scene", "moha EA logo");
        PlayScene(kMohaLogo, kFadeIn);
    }
    s_black = 0;
}

const char* MohaFireEvent(std::uint32_t type)
{
    switch(type)
    {
    case 0: return "fire_submachinegun";
    case 3: return "fire_pistol";
    case 4: return "fire_rifle";
    case 1: case 6: case 7: return "fire_grenade_launcher";
    case 8: return "fire_shotgun";
    case 10: return "fire_mounted_machinegun";
    default: return nullptr;
    }
}

void MohaTick(const Game& g, std::uint32_t now)
{
    ShakeFrame(now, g.name); /* first: cutscenes may have no player */
    MohaFindPlayer(g);
    MohaShooter(g);
    MohaState& s = g_moha;
    const std::uint32_t pawn = g_slot[M_PAWN];
    const std::uint32_t health = g_slot[M_HEALTH];
    const bool alive = pawn && g_slot[M_PAWN_HP] && health;
    char d[96];

    if(!alive)
    {
        if(s.init && s.health > 0 && health == 0 && pawn)
            Event(g, "player_death");
        if(s.chute)
            Event(g, "parachute_jump_stop", "player gone");
        if(s.sprint > 0)
            Event(g, "sprint_stop", "player gone");
        if(s.flying)
            Event(g, "flying_stop", "player gone");
        s = MohaState{};
        s.init = true;
        s.health = health;
        return;
    }

    /* Hits: health went down. */
    if(health < s.health)
    {
        const std::uint32_t drop = s.health - health;
        std::snprintf(d, sizeof(d), "health %u -> %u", s.health, health);
        Event(g, drop <= 50 ? "hit_normal" : drop <= 150 ? "hit_double" : "hit_severe", d);
    }
    s.health = health;

    /* Fire: ammo went down on the same weapon. */
    const std::uint32_t weapon = g_slot[M_WEAPON];
    const std::int32_t ammo = (std::int32_t)g_slot[M_AMMO];
    if(weapon != s.weapon)
    {
        std::snprintf(d, sizeof(d), "weapon %08X type %u ammo %d", weapon, g_slot[M_WTYPE], ammo);
        Raw(g, d);
        s.weapon = weapon;
        s.ammo = ammo;
    }
    else
    {
        if(ammo < s.ammo && ammo > -1)
        {
            const std::uint32_t type = g_slot[M_WTYPE];
            const char* ev = MohaFireEvent(type);
            std::snprintf(d, sizeof(d), "type %u ammo %d", type, ammo);
            Event(g, ev ? ev : "fire_weapon", d);
        }
        s.ammo = ammo;
    }

    /* Upgrade: weapon XP passed the next step of 25. */
    const long level = std::lround(SlotFloat(M_XP) / 25.0f);
    if(s.xp_level >= 0 && level > s.xp_level && level > 0)
    {
        std::snprintf(d, sizeof(d), "level %ld", level);
        Event(g, "weapon_upgrade", d);
    }
    s.xp_level = level;

    /* Movement, at most every 100 ms: pawn location is at +0xE8 (x, y, z). */
    if(now - s.move_ms < 100)
        return;
    float pos[3];
    if(!SafeRead(reinterpret_cast<const void*>((std::uintptr_t)pawn + 0xE8), pos, sizeof(pos)))
    {
        s.have_pos = false;
        return;
    }
    if(!s.have_pos)
    {
        std::memcpy(s.pos, pos, sizeof(pos));
        s.move_ms = now;
        s.have_pos = true;
        return;
    }
    const float dt = (float)(now - s.move_ms) / 1000.0f;
    const float dx = pos[0] - s.pos[0], dy = pos[1] - s.pos[1], dz = pos[2] - s.pos[2];
    const float speed = std::sqrt(dx * dx + dy * dy + dz * dz) / dt;
    const float vz = dz / dt;
    std::memcpy(s.pos, pos, sizeof(pos));
    s.move_ms = now;
    if(speed > 2600.0f)
        return; /* teleport / respawn, not movement */
    std::int32_t yaw; /* 65536 = a full turn, + = right */
    if(dx * dx + dy * dy > 100.0f && SafeRead(reinterpret_cast<const void*>((std::uintptr_t)pawn + 0xF8), &yaw, 4))
        WindFrom(std::atan2(dy, dx) - (float)(yaw & 0xFFFF) * 6.2831853f / 65536.f);

    /* In the plane (or anything else far faster than a soldier runs). */
    if(!s.flying && speed > 1200.0f)
    {
        s.flying = true;
        if(s.sprint > 0)
            Event(g, "sprint_stop");
        s.sprint = 0;
        std::snprintf(d, sizeof(d), "speed %.0f z %.0f", speed, pos[2]);
        Event(g, "flying_start", d);
    }
    else if(s.flying && speed < 900.0f)
    {
        s.flying = false;
        Event(g, "flying_stop");
        s.sprint = -4; /* the last of the plane's speed is not a sprint */
    }
    if((speed > 150.0f || vz < -150.0f || vz > 150.0f) && now - s.raw_ms >= 1000)
    {
        s.raw_ms = now;
        std::snprintf(d, sizeof(d), "move speed %.0f vz %.0f z %.0f", speed, vz, pos[2]);
        Raw(g, d);
    }
    /* A long steady fall (2 s or more) is a parachute drop wherever the
     * map's floor is; a ledge drop is over well before that. */
    s.fall = vz < -250.0f ? s.fall + 1 : 0;

    /* Jumps and landings (not while the chute is open). */
    if(!s.chute)
    {
        if(!s.air && vz > 300.0f)
        {
            s.air = true;
            s.min_vz = 0.f;
            std::snprintf(d, sizeof(d), "vz %.0f", vz);
            Event(g, "jump", d);
        }
        else if(!s.air && vz < -300.0f)
        {
            s.air = true;
            s.min_vz = vz;
        }
        else if(s.air)
        {
            if(vz < s.min_vz)
                s.min_vz = vz;
            if(vz > -50.0f && vz < 50.0f)
            {
                s.air = false;
                if(s.min_vz < -380.0f)
                {
                    std::snprintf(d, sizeof(d), "fell at %.0f", s.min_vz);
                    Event(g, s.min_vz < -900.0f ? "landed_hard" : "landed", d);
                }
            }
        }
    }

    if(!s.chute)
    {
        if((pos[2] > 9000.0f && vz < -500.0f) || s.fall >= 20)
        {
            s.air = false;
            s.chute = true;
            std::snprintf(d, sizeof(d), "z %.0f vz %.0f", pos[2], vz);
            Event(g, "parachute_jump_start", d);
            return;
        }
    }
    else
    {
        if(vz > -50.0f)
        {
            s.chute = false;
            Event(g, "parachute_jump_stop");
        }
        return;
    }

    if(s.flying)
        return;
    if(s.sprint > 0)
    {
        if(speed < 500.0f)
        {
            if(--s.sprint <= 0)
                Event(g, "sprint_stop");
        }
        else if(s.sprint < 2)
            ++s.sprint;
    }
    else
    {
        if(speed > 550.0f)
        {
            if(++s.sprint > 0)
            {
                std::snprintf(d, sizeof(d), "speed %.0f", speed);
                Event(g, "sprint_start", d);
            }
        }
        else if(s.sprint > -1)
            --s.sprint;
    }
}

/* ================================================================ Assassin's Creed */

/* Spots found by reading what Philips' Fx032 hooked; our own logic on top.
 * Steam DX9 exe (stamp 1208979911) and DX10 exe (stamp 1208381715). */
enum AcSlot : std::uint8_t
{
    A_HEALTH = 8, /* health blocks */
    A_ALERT,      /* alarm state 0..4 */
    A_ALERT_N,    /* times the alarm state was written (stops on loading) */
    A_WTYPE,      /* weapon type: 0 fists, 2/3 blades */
    A_KNIFE,      /* nonzero after a knife throw (we clear it) */
    A_X, A_Y, A_Z,/* player position */
    A_POS_N,      /* position updates */
    A_TIME,       /* game time (float) */
    A_PLAYER,     /* player object: buttons at +0x2C */
};

void AcPos(const Regs* r)
{
    if(SafeCopyDwords(reinterpret_cast<const void*>((std::uintptr_t)r->ecx + 0xC0), &g_slot[A_X], 3))
        g_slot[A_POS_N] = g_slot[A_POS_N] + 1;
}

/* Action prompts the game shows (the text on the four button icons). */
struct IconRing
{
    volatile LONG head;
    volatile LONG len[8];
    wchar_t txt[8][48];
} g_icons;

void AcIcon(const Regs* r)
{
    __try
    {
        const std::uintptr_t obj = r->ebp; /* std::wstring */
        const std::uint32_t cap = *reinterpret_cast<const volatile std::uint32_t*>(obj + 0x18);
        const volatile wchar_t* s = cap >= 8
            ? *reinterpret_cast<const volatile wchar_t* const*>(obj + 4)
            : reinterpret_cast<const volatile wchar_t*>(obj + 4);
        std::uint32_t n = r->eax;
        if(n > 47)
            n = 47;
        const LONG slot = g_icons.head & 7;
        for(std::uint32_t i = 0; i < n; ++i)
            g_icons.txt[slot][i] = s[i];
        g_icons.txt[slot][n] = 0;
        g_icons.len[slot] = (LONG)n;
        InterlockedIncrement(&g_icons.head);
    }
    __except(EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

enum AcAct
{
    ACT_NONE = -1,
    ACT_EAGLE, ACT_ASSASSINATE, ACT_EXIT_BLEND, ACT_BLEND, ACT_THROW, ACT_ATTACK,
    ACT_PUNCH, ACT_KICK, ACT_DISMOUNT, ACT_MOUNT, ACT_GALLOP, ACT_SPRINT, ACT_JUMP,
    ACT_COUNTER, ACT_GRAB_BREAK, ACT_GRAB, ACT_DROP, ACT_TACKLE, ACT_PUSH, ACT_REAR,
    ACT_DODGE, ACT_STEP, ACT_COUNT
};

const char* const kAcActName[ACT_COUNT] = {
    "eagle_vision", "assassinate", "exit_blend", "blend", "throw_knife", "attack",
    "punch", "kick", "dismount", "mount", "gallop", "sprint", "jump",
    "counter", "grab_break", "grab", "drop", "tackle", "gentle_push", "rear",
    "dodge", "step",
};

/* Prompt words in the game's five languages, longest first where one
 * contains another (exit blend / blend, dismount / mount). Lower case;
 * words with accents are matched on their plain part. */
struct AcWord
{
    const wchar_t* w;
    AcAct act;
};
const AcWord kAcWords[] = {
    {L"eagle vision", ACT_EAGLE}, {L"vision d'aigle", ACT_EAGLE}, {L"adlerauge", ACT_EAGLE},
    {L"occhio dell'aquila", ACT_EAGLE}, {L"guila", ACT_EAGLE},
    {L"assassinate", ACT_ASSASSINATE}, {L"assassiner", ACT_ASSASSINATE},
    {L"assassinare", ACT_ASSASSINATE}, {L"asesinar", ACT_ASSASSINATE},
    {L"exit blend", ACT_EXIT_BLEND}, {L"fin dissimuler", ACT_EXIT_BLEND},
    {L"untert. beenden", ACT_EXIT_BLEND}, {L"cessare mimetismo", ACT_EXIT_BLEND},
    {L"dejar de mezclarse", ACT_EXIT_BLEND},
    {L"blend", ACT_BLEND}, {L"se dissimuler", ACT_BLEND}, {L"untertauchen", ACT_BLEND},
    {L"mimetizzarsi", ACT_BLEND}, {L"mezclarse", ACT_BLEND},
    {L"throw knife", ACT_THROW}, {L"lancer couteau", ACT_THROW}, {L"messer werfen", ACT_THROW},
    {L"lanciare pugnale", ACT_THROW}, {L"lanzar cuchillo", ACT_THROW},
    {L"attack", ACT_ATTACK}, {L"attaquer", ACT_ATTACK}, {L"angreifen", ACT_ATTACK},
    {L"attaccare", ACT_ATTACK}, {L"atacar", ACT_ATTACK},
    {L"punch", ACT_PUNCH}, {L"frapper", ACT_PUNCH}, {L"schlagen", ACT_PUNCH},
    {L"pugno", ACT_PUNCH}, {L"etazo", ACT_PUNCH},
    {L"kick", ACT_KICK}, {L"coup de pied", ACT_KICK}, {L"treten", ACT_KICK},
    {L"calcio", ACT_KICK}, {L"patada", ACT_KICK},
    {L"dismount", ACT_DISMOUNT}, {L"descendre", ACT_DISMOUNT}, {L"absitzen", ACT_DISMOUNT},
    {L"smontare", ACT_DISMOUNT}, {L"desmontar", ACT_DISMOUNT},
    {L"mount", ACT_MOUNT}, {L"cheval", ACT_MOUNT}, {L"aufsitzen", ACT_MOUNT},
    {L"montare", ACT_MOUNT}, {L"montar", ACT_MOUNT},
    {L"gallop", ACT_GALLOP}, {L"galop", ACT_GALLOP}, {L"galoppieren", ACT_GALLOP},
    {L"galoppare", ACT_GALLOP}, {L"galope", ACT_GALLOP},
    {L"sprint", ACT_SPRINT}, {L"corsa acrobatica", ACT_SPRINT}, {L"carrera libre", ACT_SPRINT},
    {L"jump", ACT_JUMP}, {L"sauter", ACT_JUMP}, {L"springen", ACT_JUMP},
    {L"saltare", ACT_JUMP}, {L"saltar", ACT_JUMP},
    {L"counter", ACT_COUNTER}, {L"contrer une prise", ACT_GRAB_BREAK}, {L"contrer", ACT_COUNTER},
    {L"kontern", ACT_COUNTER}, {L"contrastare", ACT_COUNTER}, {L"contrarrestar", ACT_COUNTER},
    {L"grab break", ACT_GRAB_BREAK}, {L"losrei", ACT_GRAB_BREAK}, {L"divincolarsi", ACT_GRAB_BREAK},
    {L"zafarse", ACT_GRAB_BREAK},
    {L"grasp", ACT_GRAB}, {L"grab", ACT_GRAB}, {L"saisir", ACT_GRAB}, {L"greifen", ACT_GRAB},
    {L"packen", ACT_GRAB}, {L"afferrare", ACT_GRAB}, {L"agguantare", ACT_GRAB},
    {L"agarrar", ACT_GRAB},
    {L"drop", ACT_DROP}, {L"cher prise", ACT_DROP}, {L"fallen lass", ACT_DROP},
    {L"calarsi", ACT_DROP}, {L"soltarse", ACT_DROP},
    {L"tackle", ACT_TACKLE}, {L"bousculer", ACT_TACKLE}, {L"rempeln", ACT_TACKLE},
    {L"urtare", ACT_TACKLE}, {L"cochar", ACT_TACKLE},
    {L"gentle push", ACT_PUSH}, {L"carter", ACT_PUSH}, {L"leicht sto", ACT_PUSH},
    {L"scostare", ACT_PUSH}, {L"apartar a un lado", ACT_PUSH},
    {L"rear", ACT_REAR}, {L"cabrer", ACT_REAR}, {L"aufb", ACT_REAR}, {L"impennare", ACT_REAR},
    {L"rampar", ACT_REAR},
    {L"dodge", ACT_DODGE}, {L"esquiver", ACT_DODGE}, {L"ausweichen", ACT_DODGE},
    {L"schivare", ACT_DODGE}, {L"esquivar", ACT_DODGE},
    {L"step", ACT_STEP}, {L"pas en avant", ACT_STEP}, {L"schritt", ACT_STEP},
    {L"balzo", ACT_STEP}, {L"paso", ACT_STEP},
};

AcAct AcMatch(const wchar_t* text)
{
    wchar_t low[48];
    int n = 0;
    for(; text[n] && n < 47; ++n)
        low[n] = text[n];
    low[n] = 0;
    CharLowerBuffW(low, (DWORD)n);
    for(const AcWord& w : kAcWords)
        if(std::wcsstr(low, w.w))
            return w.act;
    return ACT_NONE;
}

/* Thresholds for movement, in game units per second. First guesses: the
 * game.raw "move" lines are there to tune them. */
constexpr float kAcRunOn = 3.5f, kAcRunOff = 2.5f;
constexpr float kAcSprintOn = 6.0f, kAcSprintOff = 5.0f;
constexpr float kAcJumpVz = 3.0f, kAcFallVz = -4.0f, kAcLeapVz = -10.0f;
constexpr float kAcTeleport = 60.0f;

struct AcState
{
    bool init = false;
    std::uint32_t health = 0, alert = 0, wtype = 0xFFFFFFFFu;
    std::uint32_t alert_n = 0, pos_n = 0, time_bits = 0;
    int frozen = 0;
    bool loading = false;
    LONG icon_seen = 0;
    std::uint32_t act_ms[ACT_COUNT]{};
    std::uint8_t held[4]{};
    bool eagle = false, blending = false;
    std::uint32_t attack_ms = 0;
    /* movement */
    std::uint32_t move_ms = 0, raw_ms = 0, fall_ms = 0;
    float pos[3]{};
    bool have_pos = false, running = false, sprinting = false;
    bool airborne = false, leap = false;
} g_ac;

bool AcRecent(const AcState& s, AcAct a, std::uint32_t now)
{
    return s.act_ms[a] && now - s.act_ms[a] < 1500;
}

void AcTick(const Game& g, std::uint32_t now)
{
    AcState& s = g_ac;
    char d[160];
    const std::uint32_t health = g_slot[A_HEALTH], alert = g_slot[A_ALERT], wtype = g_slot[A_WTYPE];
    const std::uint32_t alert_n = g_slot[A_ALERT_N], time_bits = g_slot[A_TIME];
    if(!s.init)
    {
        s.init = true;
        s.health = health;
        s.alert = alert;
        s.alert_n = alert_n;
        s.time_bits = time_bits;
        s.icon_seen = g_icons.head;
    }

    /* Loading: the game stops updating its alarm state and its clock. */
    if(alert_n == s.alert_n && time_bits == s.time_bits)
    {
        if(!s.loading && ++s.frozen > 6)
        {
            s.loading = true;
            Event(g, "loading_screen_start");
        }
    }
    else
    {
        s.frozen = 0;
        if(s.loading)
        {
            s.loading = false;
            Event(g, "loading_screen_stop");
        }
    }
    s.alert_n = alert_n;
    s.time_bits = time_bits;
    if(s.loading)
        return;

    /* Hits: health is in blocks. */
    if(health < s.health && s.health - health < 64)
    {
        const std::uint32_t drop = s.health - health;
        std::snprintf(d, sizeof(d), "health %u -> %u", s.health, health);
        Event(g, drop >= 3 ? "hit_severe" : drop == 2 ? "hit_double" : "hit_normal", d);
    }
    else if(health > s.health)
    {
        std::snprintf(d, sizeof(d), "health %u -> %u", s.health, health);
        Raw(g, d);
    }
    s.health = health;

    if(alert != s.alert)
    {
        std::snprintf(d, sizeof(d), "%u -> %u", s.alert, alert);
        Event(g, "alarm_state", d);
        s.alert = alert;
    }
    if(wtype != s.wtype)
    {
        std::snprintf(d, sizeof(d), "weapon type %u", wtype);
        Raw(g, d);
        s.wtype = wtype;
    }
    if(g_slot[A_KNIFE])
    {
        g_slot[A_KNIFE] = 0;
        Event(g, "throw_knife");
    }

    /* Prompts shown since last frame. */
    const LONG head = g_icons.head;
    if(head - s.icon_seen > 8)
        s.icon_seen = head - 8;
    for(; s.icon_seen < head; ++s.icon_seen)
    {
        const int i = s.icon_seen & 7;
        wchar_t w[48];
        std::memcpy(w, g_icons.txt[i], sizeof(w));
        w[47] = 0;
        const AcAct a = AcMatch(w);
        if(a != ACT_NONE)
        {
            if(!AcRecent(s, a, now))
            {
                char u[96];
                WideCharToMultiByte(CP_UTF8, 0, w, -1, u, sizeof(u), nullptr, nullptr);
                std::snprintf(d, sizeof(d), "prompt '%s' = %s", u, kAcActName[a]);
                Raw(g, d);
            }
            s.act_ms[a] = now;
        }
    }

    /* Buttons: head, weapon hand, empty hand, legs (player + 0x2C). */
    std::uint8_t in[13];
    const std::uintptr_t player = g_slot[A_PLAYER];
    if(player && SafeRead(reinterpret_cast<const void*>(player + 0x2C), in, sizeof(in)))
    {
        for(int b = 0; b < 4; ++b)
        {
            const std::uint8_t h = in[1 + b] ? 1 : 0;
            if(h == s.held[b])
                continue;
            s.held[b] = h;
            std::snprintf(d, sizeof(d), "button %d %s", b, h ? "down" : "up");
            Raw(g, d);
            if(b == 0)
            {
                if(h && !s.eagle)
                {
                    s.eagle = true;
                    Event(g, "eagle_vision_start");
                }
                else if(!h && s.eagle)
                {
                    s.eagle = false;
                    Event(g, "eagle_vision_stop");
                }
            }
            else if(b == 1 && h)
            {
                if(AcRecent(s, ACT_ASSASSINATE, now))
                    Event(g, "assassinate");
                else if(now - s.attack_ms > 300)
                    Event(g, wtype == 0 ? "punch" : "sword_attack");
                s.attack_ms = now;
            }
            else if(b == 3)
            {
                if(h && AcRecent(s, ACT_BLEND, now) && !s.blending)
                {
                    s.blending = true;
                    Event(g, "blend_start");
                }
                else if(!h && s.blending)
                {
                    s.blending = false;
                    Event(g, "blend_stop");
                }
                if(h && AcRecent(s, ACT_MOUNT, now))
                    Event(g, "mount_horse");
                if(h && AcRecent(s, ACT_DISMOUNT, now))
                    Event(g, "dismount_horse");
            }
        }
    }

    /* Movement from the player position, every 100 ms or more. */
    if(g_slot[A_POS_N] == s.pos_n || now - s.move_ms < 100)
        return;
    s.pos_n = g_slot[A_POS_N];
    float pos[3];
    for(int k = 0; k < 3; ++k)
        pos[k] = SlotFloat(A_X + k);
    if(!s.have_pos)
    {
        std::memcpy(s.pos, pos, sizeof(pos));
        s.move_ms = now;
        s.have_pos = true;
        return;
    }
    const float dt = (float)(now - s.move_ms) / 1000.0f;
    const float dx = pos[0] - s.pos[0], dy = pos[1] - s.pos[1], dz = pos[2] - s.pos[2];
    const float hs = std::sqrt(dx * dx + dy * dy) / dt, vz = dz / dt;
    std::memcpy(s.pos, pos, sizeof(pos));
    s.move_ms = now;
    if(hs > kAcTeleport || std::fabs(vz) > kAcTeleport)
        return;
    if((hs > 0.5f || std::fabs(vz) > 1.0f) && now - s.raw_ms >= 1000)
    {
        s.raw_ms = now;
        std::snprintf(d, sizeof(d), "move hs %.2f vz %.2f z %.1f", hs, vz, pos[2]);
        Raw(g, d);
    }

    if(!s.running && hs > kAcRunOn)
    {
        s.running = true;
        Event(g, "running_start");
    }
    else if(s.running && hs < kAcRunOff)
    {
        s.running = false;
        Event(g, "running_stop");
    }
    if(!s.sprinting && hs > kAcSprintOn)
    {
        s.sprinting = true;
        Event(g, "sprinting_start");
    }
    else if(s.sprinting && hs < kAcSprintOff)
    {
        s.sprinting = false;
        Event(g, "sprinting_stop");
    }

    if(!s.airborne)
    {
        if(vz > kAcJumpVz || vz < kAcFallVz)
        {
            s.airborne = true;
            s.fall_ms = 0;
            if(vz > kAcJumpVz)
                Event(g, "jump");
        }
    }
    else
    {
        if(vz < kAcLeapVz)
        {
            if(!s.fall_ms)
                s.fall_ms = now;
            else if(!s.leap && now - s.fall_ms >= 300)
            {
                s.leap = true;
                std::snprintf(d, sizeof(d), "vz %.1f", vz);
                Event(g, "leap_of_faith_start", d);
            }
        }
        if(std::fabs(vz) < 1.0f)
        {
            s.airborne = false;
            if(s.leap)
            {
                s.leap = false;
                Event(g, "leap_of_faith_stop");
            }
            Event(g, "landed");
        }
    }
}

/* ================================================================ Oblivion */

/* Philips' Fx001 read the health / magicka / stamina bars and the sneak eye off
 * the screen. We ask the game: 1.2.0416 keeps the player at a fixed address, and
 * the condition functions of its script language ("IsSneaking", ...) sit in a
 * table by name. Used only when every name and address is where we expect it.
 * See dev/Documentation/FXGEN_ADDONS_HOOKS.md. */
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

void ObSet(const Game& g, bool& state, bool want, const char* on, const char* off)
{
    if(state == want)
        return;
    state = want;
    Event(g, want ? on : off);
}

void ObStop(const Game& g)
{
    ObState& s = g_ob;
    ObSet(g, s.sneak, false, "sneak_start", "sneak_stop");
    ObSet(g, s.gallop, false, "gallop_start", "gallop_stop");
    ObSet(g, s.falling, false, "falling_start", "falling_stop");
    s.have = false;
    s.cast_step = 0;
}

void ObStep(const Game& g, const ObSample& o, std::uint32_t now)
{
    ObState& s = g_ob;
    char d[120];
    /* Menus, loading and a long gap start afresh: potions, a save or a new level
     * change the values without anything having happened to the player. */
    if(o.cond[OB_MENU] || o.most[0] < 1.f || (s.have && now - s.last_ms > 500))
    {
        ObStop(g);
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
        std::snprintf(d, sizeof(d), "health %d/%.0f magicka %d/%.0f stamina %d/%.0f", o.value[0], o.most[0], o.value[1],
                      o.most[1], o.value[2], o.most[2]);
        Raw(g, d);
        return;
    }
    const int hurt = s.value[0] - o.value[0], spent = s.value[1] - o.value[1], effort = s.value[2] - o.value[2];
    std::memcpy(s.value, o.value, sizeof(s.value));

    if(o.cond[OB_DEAD] || o.value[0] <= 0)
    {
        if(!s.dead)
        {
            ObStop(g);
            s.have = true;
            s.dead = true;
            Event(g, "player_death");
        }
        return;
    }
    s.dead = false;

    /* A slow burn or poison takes a point at a time; a blow takes more at once. */
    const float part = (float)hurt / o.most[0];
    const bool hit = hurt >= 2 && part >= 0.015f;
    if(hit)
    {
        std::snprintf(d, sizeof(d), "health -%d of %.0f", hurt, o.most[0]);
        Event(g, part >= 0.25f ? "hit_severe" : part >= 0.10f ? "hit_double" : "hit_normal", d);
    }
    /* Swings and jumps cost stamina in one go; running only slows its return. */
    if(effort >= 4 && !hit)
    {
        std::snprintf(d, sizeof(d), "stamina -%d", effort);
        if(o.cond[OB_WEAPON])
            Event(g, effort >= 18 ? "swing_heavy" : "swing", d);
        else
            Raw(g, d);
    }
    if(spent >= 3)
    {
        std::snprintf(d, sizeof(d), "magicka -%d", spent);
        Event(g, "cast_1", d);
        s.cast_step = 2;
        s.cast_ms = now;
    }
    else if(s.cast_step && now - s.cast_ms >= 110u * (std::uint32_t)(s.cast_step - 1))
    {
        Event(g, s.cast_step == 2 ? "cast_2" : "cast_3");
        s.cast_step = s.cast_step == 2 ? 3 : 0;
    }
    const float left = o.most[2] >= 1.f ? (float)o.value[2] / o.most[2] : 1.f;
    if(!s.tired && left < 0.35f)
    {
        s.tired = true;
        Event(g, "tired");
    }
    else if(s.tired && left > 0.5f)
        s.tired = false;
    ObSet(g, s.sneak, o.cond[OB_SNEAK], "sneak_start", "sneak_stop");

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
        ObSet(g, s.falling, false, "falling_start", "falling_stop");
        return; /* through a door */
    }
    if(now - s.raw_ms >= 1000 && (hs > 50.f || std::fabs(vz) > 200.f))
    {
        s.raw_ms = now;
        std::snprintf(d, sizeof(d), "move hs %.0f vz %.0f horse %d swim %d", hs, vz, o.cond[OB_HORSE], o.cond[OB_SWIM]);
        Raw(g, d);
    }
    if(hs > 50.f)
        WindFrom(std::atan2(dx, dy) - o.facing);
    ObSet(g, s.gallop, o.cond[OB_HORSE] && hs > (s.gallop ? 350.f : 450.f), "gallop_start", "gallop_stop");
    if(!s.falling)
    {
        s.min_vz = vz;
        ObSet(g, s.falling, vz < -600.f && !o.cond[OB_SWIM], "falling_start", "falling_stop");
    }
    else
    {
        s.min_vz = vz < s.min_vz ? vz : s.min_vz;
        if(vz > -150.f)
        {
            ObSet(g, s.falling, false, "falling_start", "falling_stop");
            if(!o.cond[OB_SWIM])
                Event(g, s.min_vz < -1200.f ? "landed_hard" : "landed");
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

void ObTick(const Game& g, std::uint32_t now)
{
    /* The game's functions are for its main thread, the one that owns the window. */
    static DWORD s_main = 0;
    if(!s_main)
        EnumWindows(&ObWindow, reinterpret_cast<LPARAM>(&s_main));
    if(!s_main || GetCurrentThreadId() != s_main)
        return;
    ObSample o{};
    if(ObRead(o))
        ObStep(g, o, now);
    else if(g_ob.have)
        ObStop(g);
}

/* ================================================================ table */

#define AC_SPOTS(r0, r1, r2, r3, r4, r5, r6, r7, r8, r9)                                        \
    {                                                                                          \
        /* test eax,eax; mov [esi+14h],eax : health */                                         \
        {r0, {0x85, 0xC0, 0x89, 0x46, 0x14}, 5, -1, {{Op::Store, EAX, A_HEALTH}}},             \
        /* mov edi,ecx; mov eax,[edi+28h] : alarm state (ebx) */                               \
        {r1, {0x8B, 0xF9, 0x8B, 0x47, 0x28}, 5, -1,                                            \
         {{Op::Store, EBX, A_ALERT}, {Op::Count, 0, A_ALERT_N}}},                              \
        /* mov esi,ecx; mov [esi+5Ch],eax : weapon type */                                     \
        {r2, {0x8B, 0xF1, 0x89, 0x46, 0x5C}, 5, -1, {{Op::Store, EAX, A_WTYPE}}},              \
        /* mov [esi+284h],edi / [esi+28Ch],ebx / [esi+288h],ebp : knife thrown */              \
        {r3, {0x89, 0xBE, 0x84, 0x02, 0x00, 0x00}, 6, -1, {{Op::Store, EAX, A_KNIFE}}},        \
        {r4, {0x89, 0x9E, 0x8C, 0x02, 0x00, 0x00}, 6, -1, {{Op::Store, EAX, A_KNIFE}}},        \
        {r5, {0x89, 0xAE, 0x88, 0x02, 0x00, 0x00}, 6, -1, {{Op::Store, EAX, A_KNIFE}}},        \
        /* sub esp,10h; push ebx; push esi : player position at ecx+0C0h */                    \
        {r6, {0x83, 0xEC, 0x10, 0x53, 0x56}, 5, -1, {{Op::Call, 0, 0, &AcPos}}},               \
        /* movss [edi+0A8h],xmm1 : game time */                                                \
        {r7, {0xF3, 0x0F, 0x11, 0x8F, 0xA8, 0x00, 0x00, 0x00}, 8, -1,                          \
         {{Op::StoreXmm, 1, A_TIME}}},                                                         \
        /* call ... : player object (esi) */                                                   \
        {r8, {0xE8, 0x6F, 0xFA, 0xFF, 0xFF}, 5, 0, {{Op::Store, ESI, A_PLAYER}}},              \
        /* cmp [esp+7Ch],bl; pop edi : prompt text (std::wstring at ebp, length eax) */        \
        {r9, {0x38, 0x5C, 0x24, 0x7C, 0x5F}, 5, -1, {{Op::Call, 0, 0, &AcIcon}}},              \
    }

const Game kGames[] = {
    {
        "moha.exe", "moha", "Steam 1203759352",
        {
            /* mov [esi+2D0h], edi : player health */
            {0x5814A6, {0x89, 0xBE, 0xD0, 0x02, 0x00, 0x00}, 6, -1,
             {{Op::Store, EDI, M_HEALTH}}},
            /* mov [esi+2D0h], eax : the player pawn, with its health */
            {0x581493, {0x89, 0x86, 0xD0, 0x02, 0x00, 0x00}, 6, -1,
             {{Op::Store, ESI, M_PAWN}, {Op::Store, EAX, M_PAWN_HP}}},
            /* push esi; mov esi, ecx; call : player gone */
            {0x5F3820, {0x56, 0x8B, 0xF1, 0xE8, 0x18, 0xFF, 0xFF, 0xFF}, 8, 3,
             {{Op::Zero, 0, M_PAWN}}},
            /* mov [edi+5FCh], eax : ammo */
            {0x5B3EDA, {0x89, 0x87, 0xFC, 0x05, 0x00, 0x00}, 6, -1,
             {{Op::Store, EAX, M_AMMO}}},
            /* mov [edi+600h], eax : weapon (ebx) and its type (edx) */
            {0x5B3EF4, {0x89, 0x87, 0x00, 0x06, 0x00, 0x00}, 6, -1,
             {{Op::Store, EBX, M_WEAPON}, {Op::Store, EDX, M_WTYPE}}},
            /* fld [esp+0Ch]; fst [edi+5Ch] : weapon XP */
            {0x5DF926, {0xD9, 0x44, 0x24, 0x0C, 0xD9, 0x57, 0x5C}, 7, -1,
             {{Op::StoreSt0, 0, M_XP}}},
            /* cmp dword [esp+18h],0 : a controller that may not be there */
            {0x24242, {0x83, 0x7C, 0x24, 0x18, 0x00}, 5, -1, {{Op::Call, 0, 0, &MohaPad}}},
            /* push ebp; mov ebp,esp; and esp,-16 : one camera shake, one frame */
            {0x5DBEB0, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0}, 6, -1, {{Op::Call, 0, 0, &MohaShake}}},
            /* mov eax,fs:[0] : one playing animation, one frame */
            {0x252350, {0x64, 0xA1, 0x00, 0x00, 0x00, 0x00}, 6, -1, {{Op::Call, 0, 0, &MohaAnimation}}},
        },
        9, &MohaTick,
    },
    {"assassinscreed_dx9.exe", "ac", "Steam DX9 1208979911",
     AC_SPOTS(0x75161D, 0x7519F6, 0xA8C538, 0x6F11EC, 0x6F120A, 0x6F122B, 0x291F00, 0x7CDBF8, 0x77942C, 0x746B21),
     10, &AcTick},
    {"assassinscreed_dx10.exe", "ac", "Steam DX10 1208381715",
     AC_SPOTS(0x92560D, 0x9259E6, 0xC5F378, 0x8CEC2C, 0x8CEC4A, 0x8CEC6B, 0x2CF410, 0x9A1BC8, 0x94D41C, 0x044121),
     10, &AcTick},
    {"oblivion.exe", "oblivion", "1.2.0416", {}, 0, &ObTick, &ObReady},
};

/* Rainbow Six Vegas 2: three builds, 11 spots each (Philips' Fx034). */
const std::uint32_t kR6v2Rvas[] = {
    0xB9429D, 0xB93317, 0xA857CD, 0x44434A, 0x4442C1, 0x373FC2, 0xA85A35, 0x75E650, 0xB9ACD9, 0xB9A9AF, 0x100B16,
    0xB99AED, 0xB98B67, 0xA89CFD, 0x4465AA, 0x446521, 0x375D72, 0xA89F65, 0x761570, 0xBA0569, 0xBA023F, 0x100B26,
    0xB9F86D, 0xB9E8E7, 0xA8F62D, 0x449D1A, 0x449C91, 0x376D92, 0xA8F895, 0x766BB0, 0xBA62F4, 0xBA5FC7, 0x100E06,
};
const Probe kProbes[] = {
    {"r6vegas2_game.exe", "r6v2", 3, 11, kR6v2Rvas},
};

/* ================================================================ install */

const Game* g_game = nullptr;
bool g_tried = false;

void ExeName(char* out, std::size_t n)
{
    out[0] = 0;
    char path[MAX_PATH]{};
    if(!GetModuleFileNameA(nullptr, path, MAX_PATH))
        return;
    const char* base = path;
    for(const char* p = path; *p; ++p)
        if(*p == '\\' || *p == '/')
            base = p + 1;
    std::size_t i = 0;
    for(; base[i] && i + 1 < n; ++i)
        out[i] = (char)((base[i] >= 'A' && base[i] <= 'Z') ? base[i] + 32 : base[i]);
    out[i] = 0;
}

void Put8(std::uint8_t*& p, std::uint8_t v) { *p++ = v; }
void Put32(std::uint8_t*& p, std::uint32_t v) { std::memcpy(p, &v, 4); p += 4; }

/* Builds one stub: original bytes, captures, jmp back. Returns bytes used. */
std::size_t BuildStub(std::uint8_t* stub, std::uint8_t* at, const Spot& s)
{
    std::uint8_t* p = stub;
    std::memcpy(p, s.sig, s.len);
    if(s.call_at >= 0)
    {
        /* rel32 is relative to the end of that instruction: re-aim it. */
        std::int32_t rel;
        std::memcpy(&rel, s.sig + s.call_at + 1, 4);
        const std::uintptr_t target = (std::uintptr_t)at + s.call_at + 5 + rel;
        const std::int32_t nrel = (std::int32_t)(target - ((std::uintptr_t)p + s.call_at + 5));
        std::memcpy(p + s.call_at + 1, &nrel, 4);
    }
    p += s.len;
    Put8(p, 0x9C); /* pushfd */
    Put8(p, 0xFC); /* cld, for our C callbacks (popfd puts it back) */
    for(const Capture& c : s.cap)
    {
        const std::uint32_t addr = (std::uint32_t)(std::uintptr_t)&g_slot[c.slot];
        switch(c.op)
        {
        case Op::Store: /* mov [addr], reg */
            Put8(p, 0x89);
            Put8(p, (std::uint8_t)(0x05 | (c.reg << 3)));
            Put32(p, addr);
            break;
        case Op::Zero: /* mov dword [addr], 0 */
            Put8(p, 0xC7);
            Put8(p, 0x05);
            Put32(p, addr);
            Put32(p, 0);
            break;
        case Op::Count: /* inc dword [addr] */
            Put8(p, 0xFF);
            Put8(p, 0x05);
            Put32(p, addr);
            break;
        case Op::StoreSt0: /* fst dword [addr] */
            Put8(p, 0xD9);
            Put8(p, 0x15);
            Put32(p, addr);
            break;
        case Op::StoreXmm: /* movss [addr], xmmN */
            Put8(p, 0xF3);
            Put8(p, 0x0F);
            Put8(p, 0x11);
            Put8(p, (std::uint8_t)(0x05 | (c.reg << 3)));
            Put32(p, addr);
            break;
        case Op::Call: /* pushad; push esp; call fn; add esp,4; popad */
            Put8(p, 0x60);
            Put8(p, 0x54);
            Put8(p, 0xE8);
            Put32(p, (std::uint32_t)((std::uintptr_t)c.fn - ((std::uintptr_t)p + 4)));
            Put8(p, 0x83);
            Put8(p, 0xC4);
            Put8(p, 0x04);
            Put8(p, 0x61);
            break;
        case Op::None:
            break;
        }
    }
    Put8(p, 0x9D); /* popfd */
    Put8(p, 0xE9); /* jmp back */
    Put32(p, (std::uint32_t)((std::uintptr_t)(at + s.len) - ((std::uintptr_t)p + 4)));
    return (std::size_t)(p - stub);
}

/* -1 if every spot matches, else the first spot (0-based) that does not. */
int FirstMismatch(const Game& g, std::uint8_t* base)
{
    for(int i = 0; i < g.spot_count; ++i)
    {
        const Spot& s = g.spots[i];
        std::uint8_t cur[12]{};
        if(!SafeRead(base + s.rva, cur, s.len) || std::memcmp(cur, s.sig, s.len) != 0)
            return i;
    }
    return -1;
}

bool Install(const Game& g, std::uint8_t* base)
{
    if(!base || FirstMismatch(g, base) >= 0 || (g.check && !g.check(base)))
        return false;
    g_base = base;
    if(!g.spot_count)
    {
        char on[120];
        std::snprintf(on, sizeof(on), "%s: reading the game's own values (build %s)", g.name, g.build);
        GwCapture::LogApiAlways("gamehooks.on", on);
        return true;
    }

    std::uint8_t* stubs = static_cast<std::uint8_t*>(
        VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if(!stubs)
        return false;

    std::uint8_t* next = stubs;
    for(int i = 0; i < g.spot_count; ++i)
    {
        const Spot& s = g.spots[i];
        std::uint8_t* at = base + s.rva;
        std::uint8_t* stub = next;
        next += (BuildStub(stub, at, s) + 15) & ~std::size_t(15);

        DWORD old = 0;
        if(!VirtualProtect(at, s.len, PAGE_EXECUTE_READWRITE, &old))
            continue;
        std::uint8_t patch[12];
        std::memset(patch, 0x90, sizeof(patch));
        patch[0] = 0xE9;
        const std::int32_t rel = (std::int32_t)((std::uintptr_t)stub - ((std::uintptr_t)at + 5));
        std::memcpy(patch + 1, &rel, 4);
        /* Tail first, the jmp's first bytes last, so a thread passing by
         * sees either the old instruction start or the whole jmp. */
        std::memcpy(at + 5, patch + 5, s.len - 5);
        std::memcpy(at + 1, patch + 1, 4);
        at[0] = 0xE9;
        VirtualProtect(at, s.len, old, &old);
    }
    FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
    DWORD old = 0;
    VirtualProtect(stubs, 4096, PAGE_EXECUTE_READ, &old);

    char d[200];
    std::snprintf(d, sizeof(d), "%s: %d hooks in (build %s)", g.name, g.spot_count, g.build);
    GwCapture::LogApiAlways("gamehooks.on", d);
    return true;
}

void RunProbe(const Probe& pr, std::uint8_t* base)
{
    char d[220];
    for(int b = 0; b < pr.builds; ++b)
        for(int k = 0; k < pr.spots; ++k)
        {
            const std::uint32_t rva = pr.rvas[b * pr.spots + k];
            std::uint8_t cur[16]{};
            int n = std::snprintf(d, sizeof(d), "%s build %d spot %d rva %06X:", pr.name, b, k + 1, rva);
            if(!SafeRead(base + rva, cur, sizeof(cur)))
                std::snprintf(d + n, sizeof(d) - n, " unreadable");
            else
                for(std::uint8_t c : cur)
                    n += std::snprintf(d + n, sizeof(d) - n, " %02X", c);
            GwCapture::LogApiAlways("gamehooks.probe", d);
        }
}

} // namespace

bool Mix(std::uint32_t now, std::uint32_t* grid27, float* fan9, float* rumble9, float* speed9, std::uint8_t* wave9)
{
    bool any = false;
    float light[27][3]{}; /* layer * 9 + cell, like the grid */
    float light_a[27]{};
    const std::uint32_t since_hit = Since(now, g_hit_ms.load());
    AcquireSRWLockExclusive(&g_fx_lock);
    for(Voice& v : g_voice)
    {
        if(!v.def)
            continue;
        bool done;
        const float e = Envelope(v, now, &done) * v.part->level;
        if(done)
        {
            v = Voice{};
            continue;
        }
        any = true;
        const FxPart& p = *v.part;
        /* A hit plays on the side it came from, when the game told us (within a frame
         * or two of the health change; older news belongs to another hit). */
        const bool aimed = std::strncmp(v.def->ev, "hit_", 4) == 0 && g_hit_ms.load() != 0
                           && (std::int32_t)(g_hit_ms.load() - v.start) > -150;
        float left = 1.f, right = 1.f;
        if(aimed)
            HitSides(g_hit_angle.load(), &left, &right);
        const bool run_wind = p.kind == Part::Fan && g_wind_ms.load() != 0 && Since(now, g_wind_ms.load()) < 2000
                              && IsRunWind(v.def->ev);
        const float full = e;
        for(int c = 0; c < 9; ++c)
        {
            if(!(p.cells & (1u << c)))
                continue;
            float e = full;
            if(aimed && p.kind == Part::Rumble)
                e *= (c % 3 == 0 ? left : c % 3 == 2 ? right : left < right ? left : right) * HitFeel(since_hit);
            else if(aimed && p.kind == Part::Light)
                e *= HitGlow(g_hit_angle.load(), c);
            else if(run_wind)
                e *= WindShare(g_wind_angle.load(), c);
            switch(p.kind)
            {
            case Part::Fan:
                if(e > fan9[c])
                    fan9[c] = e;
                break;
            case Part::Rumble:
                if(e > rumble9[c])
                {
                    rumble9[c] = e;
                    speed9[c] = p.speed;
                    wave9[c] = p.wave;
                }
                break;
            case Part::Light:
                for(int layer = 0; layer < 3; ++layer)
                {
                    const int z = layer * 9 + c;
                    const float a = aimed ? e * HitLayer(layer, since_hit) : e;
                    if(a <= light_a[z])
                        continue;
                    light_a[z] = a;
                    light[z][0] = (float)(p.colour & 0xFF) / 255.f;
                    light[z][1] = (float)((p.colour >> 8) & 0xFF) / 255.f;
                    light[z][2] = (float)((p.colour >> 16) & 0xFF) / 255.f;
                }
                break;
            }
        }
    }
    ReleaseSRWLockExclusive(&g_fx_lock);
    /* A timed scene: slow prop throb, the two sides a little out of step. */
    static float s_left = 0.f, s_right = 0.f, s_fan = 0.f;
    static std::uint32_t s_scene_at = 0;
    {
        const float dt = now - s_scene_at < 200 ? (float)(now - s_scene_at) / 1000.f : 0.2f;
        s_scene_at = now;
        const bool live = g_scene_ms.load() != 0 && Since(now, g_scene_ms.load()) < 250;
        const auto ease = [dt](float& v, float want, float seconds) {
            v += (want - v) * (1.f - std::exp(-dt / seconds));
            if(want == 0.f && v < 0.01f)
                v = 0.f;
        };
        ease(s_left, live ? g_scene_left.load() : 0.f, live ? 0.06f : 0.25f);
        ease(s_right, live ? g_scene_right.load() : 0.f, live ? 0.06f : 0.25f);
        ease(s_fan, live ? g_scene_fan.load() : 0.f, live ? 0.10f : 0.40f);
    }
    if(s_left > 0.f || s_right > 0.f || s_fan > 0.f)
    {
        any = true;
        for(int c = 0; c < 9; ++c)
        {
            const float v = c % 3 == 0 ? s_left : c % 3 == 2 ? s_right : 0.f;
            if(v > rumble9[c])
            {
                rumble9[c] = v;
                speed9[c] = c % 3 == 0 ? 0.10f : 0.18f;
                wave9[c] = AmbxWave::Engine;
            }
            fan9[c] = s_fan > fan9[c] ? s_fan : fan9[c];
        }
    }
    const bool showing = Since(now, g_frame_ms.load()) <= 1000;
    const float feel = HitFeel(since_hit);
    const auto shake_of = [&](ShakeOf scenery, ShakeOf hit) {
        float push_l, push_r;
        HitSides(g_hit_angle.load(), &push_l, &push_r);
        const float push = HitPush(since_hit) * (hit == SHAKE_HIT_LEFT ? push_l : push_r);
        const float a = g_shake[scenery].load(), b = (g_shake[hit].load() > push ? g_shake[hit].load() : push) * feel;
        return !showing ? 0.f : a > b ? a : b;
    };
    const float shake_l = shake_of(SHAKE_LEFT, SHAKE_HIT_LEFT), shake_r = shake_of(SHAKE_RIGHT, SHAKE_HIT_RIGHT);
    const float air = showing ? g_shake_air.load() : 0.f;
    const float pad_only = PadLevel(now);
    if(air > 0.f)
    {
        any = true;
        for(int c = 0; c < 9; ++c)
            fan9[c] = air > fan9[c] ? air : fan9[c];
    }
    if(pad_only > 0.f || shake_l > 0.f || shake_r > 0.f)
    {
        any = true;
        for(int c = 0; c < 9; ++c)
        {
            /* The middle counts for both sides, so it only gets what both have. */
            const float shake = c % 3 == 0 ? shake_l : c % 3 == 2 ? shake_r : shake_l < shake_r ? shake_l : shake_r;
            const float level = pad_only > shake ? pad_only : shake;
            if(level > rumble9[c])
            {
                rumble9[c] = level;
                speed9[c] = 1.f;
                wave9[c] = AmbxWave::None; /* follow the game's own curve as it is */
            }
        }
    }
    for(int z = 0; z < 27; ++z)
    {
        if(light_a[z] <= 0.f)
            continue;
        const float a = light_a[z] > 1.f ? 1.f : light_a[z];
        std::uint32_t& g = grid27[z];
        std::uint32_t out = 0;
        for(int ch = 0; ch < 3; ++ch)
        {
            const float base = (float)((g >> (ch * 8)) & 0xFF) / 255.f;
            const float v = base + (light[z][ch] - base) * a;
            out |= (std::uint32_t)(v * 255.f + 0.5f) << (ch * 8);
        }
        g = out;
    }
    return any;
}

void PadRumble(unsigned pad, std::uint16_t left, std::uint16_t right)
{
    if(pad >= 4)
        return;
    const std::uint32_t v = (std::uint32_t)left << 16 | right;
    const std::uint32_t was = g_pad[pad].exchange(v);
    g_pad_ms = GetTickCount();
    if((was == 0) != (v == 0)) /* started or stopped */
    {
        char d[80];
        std::snprintf(d, sizeof(d), "pad %u rumble %s left %u right %u", pad, v ? "on" : "off", left, right);
        GwCapture::LogApiAlways("pad.rumble", d);
    }
}

void Picture(float brightness)
{
    if(g_game && g_game->tick == &MohaTick)
        MohaPicture(brightness, GetTickCount());
}

void OnFrame()
{
    g_frame_ms = GetTickCount();
    if(!g_tried)
    {
        g_tried = true;
        char exe[MAX_PATH];
        ExeName(exe, sizeof(exe));
        std::uint8_t* base = reinterpret_cast<std::uint8_t*>(GetModuleHandleA(nullptr));
        const Game* known = nullptr;
        for(const Game& g : kGames)
        {
            if(std::strcmp(exe, g.exe) != 0)
                continue;
            if(!known)
                GwCapture::BeginSession();
            known = &g;
            if(Install(g, base))
            {
                g_game = &g;
                break;
            }
        }
        if(known && !g_game)
        {
            char d[200];
            std::snprintf(d, sizeof(d), "%s: no known build of %s (spot %d differs for %s), no hooks",
                          known->name, exe, FirstMismatch(*known, base) + 1, known->build);
            GwCapture::LogApiAlways("gamehooks.skip", d);
        }
        for(const Probe& pr : kProbes)
            if(std::strcmp(exe, pr.exe) == 0)
            {
                GwCapture::BeginSession();
                RunProbe(pr, base);
            }
    }
    if(g_game)
        g_game->tick(*g_game, GetTickCount());
}

#ifdef AMBX_GAMEHOOKS_TEST
/* Test harness only: hooks entry i at a fake image and reads the slots. */
bool TestInstall(void* base, int i)
{
    g_tried = true;
    if(!Install(kGames[i], (std::uint8_t*)base))
        return false;
    g_game = &kGames[i];
    return true;
}
std::uint32_t TestSlot(int i) { return g_slot[i]; }
void TestFx(const char* ev) { FxTrigger(ev); }
void TestOblivion(const int* value3, const float* most3, unsigned conds, const float* pos3, std::uint32_t now)
{
    ObSample o{};
    for(int i = 0; i < 3; ++i)
        o.value[i] = value3[i], o.most[i] = most3[i], o.pos[i] = pos3[i];
    for(int i = 0; i < OB_CONDS; ++i)
        o.cond[i] = (conds >> i) & 1u;
    for(const Game& g : kGames)
        if(g.tick == &ObTick)
            ObStep(g, o, now);
}
#endif

} // namespace AmbxGameHooks
