// SPDX-License-Identifier: GPL-2.0-or-later
/* Assassin's Creed (Steam, the DirectX 9 and 10 exes): hits, weapons, assassinations,
 * eagle vision, leaps and running, partly from the action names the game shows. */
#include "../ambx_kit.h"

#include <cmath>
#include <cwchar>

namespace
{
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

void AcPos(const AmbxRegs* r)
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

void AcIcon(const AmbxRegs* r)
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

void AcTick(std::uint32_t now)
{
    AcState& s = g_ac;
    char d[160]{};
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
            Event("loading_screen_start");
        }
    }
    else
    {
        s.frozen = 0;
        if(s.loading)
        {
            s.loading = false;
            Event("loading_screen_stop");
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
        KIT_DETAIL(d, "health %u -> %u", s.health, health);
        Event(drop >= 3 ? "hit_severe" : drop == 2 ? "hit_double" : "hit_normal", d);
    }
    else if(health > s.health)
    {
        KIT_DETAIL(d, "health %u -> %u", s.health, health);
        Raw(d);
    }
    s.health = health;

    if(alert != s.alert)
    {
        KIT_DETAIL(d, "%u -> %u", s.alert, alert);
        Event("alarm_state", d);
        s.alert = alert;
    }
    if(wtype != s.wtype)
    {
        KIT_DETAIL(d, "weapon type %u", wtype);
        Raw(d);
        s.wtype = wtype;
    }
    if(g_slot[A_KNIFE])
    {
        g_slot[A_KNIFE] = 0;
        Event("throw_knife");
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
                KIT_DETAIL(d, "prompt '%s' = %s", u, kAcActName[a]);
                Raw(d);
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
            KIT_DETAIL(d, "button %d %s", b, h ? "down" : "up");
            Raw(d);
            if(b == 0)
            {
                if(h && !s.eagle)
                {
                    s.eagle = true;
                    Event("eagle_vision_start");
                }
                else if(!h && s.eagle)
                {
                    s.eagle = false;
                    Event("eagle_vision_stop");
                }
            }
            else if(b == 1 && h)
            {
                if(AcRecent(s, ACT_ASSASSINATE, now))
                    Event("assassinate");
                else if(now - s.attack_ms > 300)
                    Event(wtype == 0 ? "punch" : "sword_attack");
                s.attack_ms = now;
            }
            else if(b == 3)
            {
                if(h && AcRecent(s, ACT_BLEND, now) && !s.blending)
                {
                    s.blending = true;
                    Event("blend_start");
                }
                else if(!h && s.blending)
                {
                    s.blending = false;
                    Event("blend_stop");
                }
                if(h && AcRecent(s, ACT_MOUNT, now))
                    Event("mount_horse");
                if(h && AcRecent(s, ACT_DISMOUNT, now))
                    Event("dismount_horse");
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
        KIT_DETAIL(d, "move hs %.2f vz %.2f z %.1f", hs, vz, pos[2]);
        Raw(d);
    }

    if(!s.running && hs > kAcRunOn)
    {
        s.running = true;
        Event("running_start");
    }
    else if(s.running && hs < kAcRunOff)
    {
        s.running = false;
        Event("running_stop");
    }
    if(!s.sprinting && hs > kAcSprintOn)
    {
        s.sprinting = true;
        Event("sprinting_start");
    }
    else if(s.sprinting && hs < kAcSprintOff)
    {
        s.sprinting = false;
        Event("sprinting_stop");
    }

    if(!s.airborne)
    {
        if(vz > kAcJumpVz || vz < kAcFallVz)
        {
            s.airborne = true;
            s.fall_ms = 0;
            if(vz > kAcJumpVz)
                Event("jump");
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
                KIT_DETAIL(d, "vz %.1f", vz);
                Event("leap_of_faith_start", d);
            }
        }
        if(std::fabs(vz) < 1.0f)
        {
            s.airborne = false;
            if(s.leap)
            {
                s.leap = false;
                Event("leap_of_faith_stop");
            }
            Event("landed");
        }
    }
}

#define AC_SPOTS(r0, r1, r2, r3, r4, r5, r6, r7, r8, r9)                                        \
    {                                                                                          \
        /* test eax,eax; mov [esi+14h],eax : health */                                         \
        {r0, {0x85, 0xC0, 0x89, 0x46, 0x14}, 5, -1, {{AmbxOp::Store, EAX, &g_slot[A_HEALTH]}}},             \
        /* mov edi,ecx; mov eax,[edi+28h] : alarm state (ebx) */                               \
        {r1, {0x8B, 0xF9, 0x8B, 0x47, 0x28}, 5, -1,                                            \
         {{AmbxOp::Store, EBX, &g_slot[A_ALERT]}, {AmbxOp::Count, 0, &g_slot[A_ALERT_N]}}},                              \
        /* mov esi,ecx; mov [esi+5Ch],eax : weapon type */                                     \
        {r2, {0x8B, 0xF1, 0x89, 0x46, 0x5C}, 5, -1, {{AmbxOp::Store, EAX, &g_slot[A_WTYPE]}}},              \
        /* mov [esi+284h],edi / [esi+28Ch],ebx / [esi+288h],ebp : knife thrown */              \
        {r3, {0x89, 0xBE, 0x84, 0x02, 0x00, 0x00}, 6, -1, {{AmbxOp::Store, EAX, &g_slot[A_KNIFE]}}},        \
        {r4, {0x89, 0x9E, 0x8C, 0x02, 0x00, 0x00}, 6, -1, {{AmbxOp::Store, EAX, &g_slot[A_KNIFE]}}},        \
        {r5, {0x89, 0xAE, 0x88, 0x02, 0x00, 0x00}, 6, -1, {{AmbxOp::Store, EAX, &g_slot[A_KNIFE]}}},        \
        /* sub esp,10h; push ebx; push esi : player position at ecx+0C0h */                    \
        {r6, {0x83, 0xEC, 0x10, 0x53, 0x56}, 5, -1, {{AmbxOp::Call, 0, nullptr, &AcPos}}},               \
        /* movss [edi+0A8h],xmm1 : game time */                                                \
        {r7, {0xF3, 0x0F, 0x11, 0x8F, 0xA8, 0x00, 0x00, 0x00}, 8, -1,                          \
         {{AmbxOp::StoreXmm, 1, &g_slot[A_TIME]}}},                                                         \
        /* call ... : player object (esi) */                                                   \
        {r8, {0xE8, 0x6F, 0xFA, 0xFF, 0xFF}, 5, 0, {{AmbxOp::Store, ESI, &g_slot[A_PLAYER]}}},              \
        /* cmp [esp+7Ch],bl; pop edi : prompt text (std::wstring at ebp, length eax) */        \
        {r9, {0x38, 0x5C, 0x24, 0x7C, 0x5F}, 5, -1, {{AmbxOp::Call, 0, nullptr, &AcIcon}}},              \
    }

const AmbxSpot kDx9[] = AC_SPOTS(0x75161D, 0x7519F6, 0xA8C538, 0x6F11EC, 0x6F120A, 0x6F122B, 0x291F00, 0x7CDBF8, 0x77942C, 0x746B21);
const AmbxSpot kDx10[] = AC_SPOTS(0x92560D, 0x9259E6, 0xC5F378, 0x8CEC2C, 0x8CEC4A, 0x8CEC6B, 0x2CF410, 0x9A1BC8, 0x94D41C, 0x044121);
} // namespace

AMBX_KIT_EXPORT
{
    static AmbxKit s_kit = {AMBX_KIT_API, "ac", nullptr, &AcTick, nullptr};
    if(!HostOk(host))
        return nullptr;
    const bool dx10 = std::strcmp(host->exe, "assassinscreed_dx10.exe") == 0;
    s_kit.build = dx10 ? "Steam DX10 1208381715" : "Steam DX9 1208979911";
    if(!host->hook(dx10 ? kDx10 : kDx9, (int)(sizeof(kDx9) / sizeof(kDx9[0])), s_kit.build))
        return nullptr;
    return &s_kit;
}
