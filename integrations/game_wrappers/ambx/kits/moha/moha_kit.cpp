// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Medal of Honor: Airborne (Steam build 1203759352).
 *
 * Reports shots, hits (from where, how far, how high), jumping, the parachute, the plane
 * ride and running, and every camera shake: the game's cutscenes are timed by shakes
 * ("TruckExplode", "Bullets_Over_the_C47", ...). Also follows the EA logo video and the
 * planes in the menu (scenes in moha.fx), passes on the sounds of the player's own hands
 * (reloading, bolt, the Garand's ping), and runs the game's controller rumble when no
 * controller is plugged in.
 */
#include "../ambx_kit.h"

#include <atomic>
#include <cmath>

namespace
{
/* Spots and meanings found by reading what Philips' Fx006 hooked. Steam build: base
 * 0x10900000. */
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
    bool flying = false;   /* in the plane */
    bool parked = false;   /* ... which stands still: some scenes start that way */
    bool door = false;     /* the plane has stopped for the jump: the player is at its open door */
    int fast = 0;          /* 100 ms steps at the plane's speed */
    int fall = 0;   /* 100 ms steps falling steadily (parachute without Philips' height test) */
    bool air = false;      /* jumped or falling */
    float min_vz = 0.f;    /* fastest fall while in the air */
    int sprint = 0; /* >0 sprinting, counts up to 2 / down to -1 */
    std::uint32_t raw_ms = 0;
} g_moha;

/* The hooks learn the player only when the health is written, which is the
 * first hit: far too late for the jump out of the plane. So look the player up each
 * frame the way the game does: engine -> first local player -> controller -> pawn. */
void MohaFindPlayer()
{
    constexpr std::uint32_t kEngine = 0xDDD964, kPawnClass = 0xC71C60; /* rva: engine pointer, player pawn's v-table */
    const auto base = (std::uintptr_t)g_host->base;
    const auto at = [](std::uintptr_t p, std::uint32_t* out) { return p && SafeRead((const void*)p, out, 4) && *out; };
    std::uint32_t engine, players, player, controller, pawn, cls, health;
    if(!at(base + kEngine, &engine) || !at(engine + 0x2A8, &players) /* how many */
       || !at(engine + 0x2A4, &players) || !at(players, &player) || !at(player + 0x40, &controller)
       || !at(controller + 0x1E0, &pawn) || !at(pawn, &cls) || cls != base + kPawnClass
       || !SafeRead((const void*)((std::uintptr_t)pawn + 0x2D0), &health, 4))
        return; /* menu, loading, or at a turret: keep what the hooks know */
    if(g_slot[M_PAWN] != pawn)
    {
        char d[64]{};
        KIT_DETAIL(d, "player %08X health %u", pawn, health);
        Raw(d);
    }
    g_slot[M_PAWN] = pawn;
    g_slot[M_PAWN_HP] = g_slot[M_HEALTH] = health;
}

/* The last hit, from MohaShake: where from (0 ahead, + right) and when. */
std::atomic<float> g_hit_angle{0.f};
std::atomic<std::uint32_t> g_hit_count{0};

/* After a hit: where the shooter stands. Pawn: position +0xE8, facing +0xF4 (pitch, yaw,
 * roll; 65536 = a full turn), who hit it last +0x390 (a controller, its pawn at +0x1E0).
 * That note can be about an older hit, so it must agree with the shake's direction. */
void MohaShooter()
{
    static std::uint32_t s_done = 0;
    const std::uint32_t hit = g_hit_count.load();
    if(hit == s_done)
        return;
    s_done = hit;
    constexpr float kUnitsPerMetre = 100.f; /* a sprint is 600 a second */
    const std::uintptr_t me = g_slot[M_PAWN];
    std::uint32_t by = 0, shooter = 0;
    float a[3], b[3];
    std::int32_t yaw = 0;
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
            g_host->hit_range(std::sqrt(flat * flat + dz * dz) / kUnitsPerMetre, std::atan2(dz, flat));
            return;
        }
    }
    g_host->hit_range(-1.f, 0.f);
}

/* In the game's controller loop, just before it skips a controller that is not
 * plugged in: `cmp [esp+18h],0`. [esp+20h] = controller, [esp+1ECh] = frame time,
 * [ebp+38h] = the view. For the first controller we do what the game does for one
 * that is there: get its force-feedback manager and let it play on. That ends in
 * XInputSetState, which we hear, and which does nothing without a controller. */
void MohaPad(const AmbxRegs* r)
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
void MohaShake(const AmbxRegs* r)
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
    if(v[3] == 0.f && shift == 0.f && (v[2] != 0.f || v[4] != 0.f))
    {
        const float angle = std::atan2(v[4], v[2]);
        const bool began = v[0] >= v[1] * 0.999f;
        g_host->hit_shake(s, angle, began);
        if(began)
        {
            g_hit_angle = angle;
            ++g_hit_count;
        }
    }
    else
        g_host->shake(s);
}

std::atomic<bool> g_moha_menu{false}; /* the menu scene has run: the logo is over */

/* Start of the function that moves a playing Matinee animation on by one frame:
 * `mov eax,fs:[0]`, the animation in ecx. +100h flags (2 playing, 4 paused), +118h
 * position, +12Ch its data: +90h length, +9Ch number of groups. Length and groups tell
 * the scenes apart. The menu reveal also runs after a mission. The cutscenes here are the
 * ones with moments the game's makers gave no camera shake, so nothing else says them. */
struct MohaScene
{
    float length;
    std::uint32_t groups;
    const char* name; /* in moha.fx */
};
const MohaScene kScenes[] = {
    {10.0017f, 13, "menu_planes"},
    {47.091f, 8, "husky_hamlet_gate"},
    {45.005f, 12, "husky_end"},
    {51.636f, 15, "avalanche_end"},
    {15.473f, 14, "neptune_tank"},
    {39.589f, 13, "neptune_casemate"},
    {43.000f, 4, "neptune_end"},
    {44.043f, 45, "market_tiger"},
    {58.468f, 19, "market_end"},
    {42.520f, 44, "factory_train"},
    {21.350f, 3, "tower_lift"},
};

void MohaAnimation(const AmbxRegs* r)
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
    if(!(at >= 0.f && at <= length))
        return;
    for(const MohaScene& s : kScenes)
    {
        if(s.groups != groups || std::fabs(length - s.length) > 0.01f)
            continue;
        if(&s == kScenes)
            g_moha_menu = true;
        static std::uint32_t s_last = 0;
        if(Now() - s_last > 1000)
            KIT_LOG("game.scene", s.name);
        s_last = Now();
        g_host->scene(s.name, at);
        return;
    }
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
            g_host->scene("ea_logo", at);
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
        KIT_LOG("game.scene", "moha EA logo");
        g_host->scene("ea_logo", kFadeIn);
    }
    s_black = 0;
}

/* Start of the function that plays a sound an animation asks for:
 * `push ebp; mov ebp,esp; and esp,-16`, the cue in ecx, the playing animation at
 * [ebp+8]. The hands' animations carry one for every click of a reload. Only taken down
 * here; MohaHands reads the names. */
struct HandSound
{
    std::uint32_t cue, animation;
};
HandSound g_sound[16];
std::atomic<std::uint32_t> g_sounds{0};

void MohaSound(const AmbxRegs* r)
{
    std::uint32_t animation;
    if(!SafeCopyDwords((const void*)((std::uintptr_t)r->ebp + 8), &animation, 1))
        return;
    const std::uint32_t n = g_sounds.load(std::memory_order_relaxed); /* the game thread only */
    g_sound[n % 16] = {r->ecx, animation};
    g_sounds.store(n + 1, std::memory_order_release);
}

/** An object's name (+0x2C into the game's table of names), or "". */
void MohaName(std::uintptr_t object, char (&out)[64])
{
    constexpr std::uint32_t kNames = 0xDF4A54;
    std::uint32_t id = 0, table = 0, entry = 0;
    wchar_t wide[63]{};
    out[0] = 0;
    if(!SafeRead((const void*)(object + 0x2C), &id, 4) || !SafeRead(g_host->base + kNames, &table, 4)
       || !SafeRead((const void*)((std::uintptr_t)table + 4u * id), &entry, 4) || !entry)
        return;
    int n = 0;
    while(n < 63 && SafeRead((const void*)((std::uintptr_t)entry + 0x10 + 2u * (unsigned)n), &wide[n], 2) && wide[n] > 32 && wide[n] < 127)
        ++n;
    for(int i = 0; i < n; ++i)
        out[i] = (char)wide[i];
    out[n] = 0;
}

/* What the player's hands did since the last frame: each sound's name is an event, and
 * moha.fx says how it feels. Other soldiers reload too, so the animation must belong to
 * the player or stand where the player stands. */
void MohaHands(std::uint32_t now)
{
    static std::uint32_t s_done = 0, s_last_ms = 0;
    static char s_last[64];
    const std::uint32_t count = g_sounds.load(std::memory_order_acquire);
    if(count - s_done > 16)
        s_done = count - 16;
    const std::uintptr_t me = g_slot[M_PAWN];
    for(; s_done != count; ++s_done)
    {
        const HandSound s = g_sound[s_done % 16];
        std::uint32_t cue = 0, body = 0, owner = 0, weapon = 0;
        if(!me || !SafeRead((const void*)((std::uintptr_t)s.cue + 0x3C), &cue, 4) || !cue
           || !SafeRead((const void*)((std::uintptr_t)s.animation + 0x3C), &body, 4) || !body
           || !SafeRead((const void*)((std::uintptr_t)body + 0x4C), &owner, 4) || !owner)
            continue;
        char name[64];
        MohaName(cue, name);
        if(!name[0] || std::strstr(name, "NPC") || std::strstr(name, "Mvmt"))
            continue; /* other soldiers, and cloth and straps */
        SafeRead((const void*)(me + 0x3A4), &weapon, 4);
        if(owner != me && owner != weapon)
        {
            float a[3], b[3];
            if(!SafeRead((const void*)(me + 0xE8), a, 12) || !SafeRead((const void*)((std::uintptr_t)owner + 0xE8), b, 12)
               || !(std::fabs(a[0] - b[0]) + std::fabs(a[1] - b[1]) + std::fabs(a[2] - b[2]) < 150.f))
            {
                char d[96]{};
                KIT_DETAIL(d, "not the player's: %s", name);
                Raw(d);
                continue;
            }
        }
        /* Hands and gun can both carry it. */
        if(!std::strcmp(name, s_last) && now - s_last_ms < 100)
            continue;
        std::memcpy(s_last, name, sizeof(s_last));
        s_last_ms = now;
        Event(name, "hands");
    }
}

/** The shot of the gun in the player's hands (its class name; "...MP" is the same gun). */
const char* MohaFireEvent(std::uint32_t type)
{
    static const struct { const char *gun, *event; } kGuns[] = {
        {"MOHAColt45", "fire_colt45"}, {"MOHAMauser", "fire_mauser"}, {"MOHAThompson", "fire_thompson"},
        {"MOHA_MP40", "fire_mp40"}, {"MOHAStg44", "fire_stg44"}, {"MOHABar", "fire_bar"},
        {"MOHAM1Garand", "fire_garand"}, {"MOHAG43", "fire_g43"}, {"MOHASpringfield", "fire_springfield"},
        {"MOHAK98", "fire_k98"}, {"MOHAM12", "fire_m12_shotgun"}, {"MOHAM18", "fire_m18"},
        {"MOHAPanzerschreck", "fire_panzerschreck"}};
    std::uint32_t weapon = 0, kind = 0;
    char gun[64] = "";
    if(SafeRead((const void*)((std::uintptr_t)g_slot[M_PAWN] + 0x3A4), &weapon, 4) && weapon
       && SafeRead((const void*)((std::uintptr_t)weapon + 0x34), &kind, 4) && kind)
        MohaName(kind, gun);
    if(std::strstr(gun, "Grenade"))
        return "throw_grenade"; /* the throw itself is felt through its sound */
    const bool launcher = std::strstr(gun, "M18") || std::strstr(gun, "Panzer");
    const bool grenade = type == 1 || type == 6 || type == 7; /* or a rifle with one on its muzzle */
    if(type != 10 && (launcher || !grenade)) /* 10: at a mounted gun, the own one is put away */
        for(const auto& g : kGuns)
            if(!std::strncmp(gun, g.gun, std::strlen(g.gun)))
                return g.event;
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

void MohaTick(std::uint32_t now)
{
    MohaFindPlayer();
    MohaShooter();
    MohaHands(now);
    MohaState& s = g_moha;
    const std::uint32_t pawn = g_slot[M_PAWN];
    const std::uint32_t health = g_slot[M_HEALTH];
    const bool alive = pawn && g_slot[M_PAWN_HP] && health;
    char d[96]{};

    if(!alive)
    {
        if(s.init && s.health > 0 && health == 0 && pawn)
            Event("player_death");
        if(s.chute)
            Event("parachute_jump_stop", "player gone");
        if(s.sprint > 0)
            Event("sprint_stop", "player gone");
        if(s.flying)
            Event("flying_stop", "player gone");
        if(s.door)
            Event("plane_door_stop", "player gone");
        s = MohaState{};
        s.init = true;
        s.health = health;
        return;
    }

    /* Hits: health went down. */
    if(health < s.health)
    {
        const std::uint32_t drop = s.health - health;
        KIT_DETAIL(d, "health %u -> %u", s.health, health);
        Event(drop <= 50 ? "hit_normal" : drop <= 150 ? "hit_double" : "hit_severe", d);
    }
    s.health = health;

    /* Fire: ammo went down on the same weapon. */
    const std::uint32_t weapon = g_slot[M_WEAPON];
    const std::int32_t ammo = (std::int32_t)g_slot[M_AMMO];
    if(weapon != s.weapon)
    {
        KIT_DETAIL(d, "weapon %08X type %u ammo %d", weapon, g_slot[M_WTYPE], ammo);
        Raw(d);
        s.weapon = weapon;
        s.ammo = ammo;
    }
    else
    {
        if(ammo < s.ammo && ammo > -1)
        {
            const std::uint32_t type = g_slot[M_WTYPE];
            const char* ev = MohaFireEvent(type);
            KIT_DETAIL(d, "type %u ammo %d", type, ammo);
            Event(ev ? ev : "fire_weapon", d);
        }
        s.ammo = ammo;
    }

    /* Upgrade: weapon XP passed the next step of 25. */
    const long level = std::lround(SlotFloat(M_XP) / 25.0f);
    if(s.xp_level >= 0 && level > s.xp_level && level > 0)
    {
        KIT_DETAIL(d, "level %ld", level);
        Event("weapon_upgrade", d);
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
    /* In the plane: far faster than a soldier runs, for more than one step (one is a
     * teleport or a respawn). Under the parachute it is only the fall. */
    constexpr float kHigh = 9000.0f; /* above any ground; 5400 is the highest seen */
    s.fast = speed > 1200.0f && !s.chute ? s.fast + 1 : 0;
    if(s.fast >= 2 && (!s.flying || s.parked))
    {
        if(s.sprint > 0)
            Event("sprint_stop");
        s.sprint = 0;
        if(s.door)
            Event("plane_door_stop", "flying on");
        KIT_DETAIL(d, "speed %.0f z %.0f", speed, pos[2]);
        if(!s.flying)
            Event("flying_start", d);
        s.flying = true;
        s.parked = s.door = false;
    }
    if(speed > 2600.0f)
    {
        if(s.fast == 1 && !s.flying && !s.door && pos[2] > kHigh)
        {
            s.flying = s.parked = true; /* put into a plane that is not moving */
            KIT_DETAIL(d, "aboard, z %.0f", pos[2]);
            Event("flying_start", d);
        }
        return;
    }
    std::int32_t yaw; /* 65536 = a full turn, + = right */
    if(dx * dx + dy * dy > 100.0f && SafeRead(reinterpret_cast<const void*>((std::uintptr_t)pawn + 0xF8), &yaw, 4))
        g_host->wind_from(std::atan2(dy, dx) - (float)(yaw & 0xFFFF) * 6.2831853f / 65536.f);

    /* Down, and hardly along: a fall, not a plane on its way down. */
    const bool drop = -vz > 2.0f * std::sqrt(dx * dx + dy * dy) / dt;
    if(s.flying && (s.parked ? pos[2] < kHigh : speed < 900.0f))
    {
        /* The game stops the plane about 3 s before the jump. */
        s.door = !s.parked && pos[2] > kHigh && !drop;
        s.flying = s.parked = false;
        if(s.door)
            Event("plane_door");
        Event("flying_stop");
        s.sprint = -4; /* the last of the plane's speed is not a sprint */
    }
    else if(s.door && pos[2] < kHigh)
    {
        s.door = false;
        Event("plane_door_stop");
    }
    if((speed > 150.0f || vz < -150.0f || vz > 150.0f) && now - s.raw_ms >= 1000)
    {
        s.raw_ms = now;
        KIT_DETAIL(d, "move speed %.0f vz %.0f z %.0f", speed, vz, pos[2]);
        Raw(d);
    }
    /* A long steady fall (2 s or more) is a parachute drop wherever the
     * map's floor is; a ledge drop is over well before that. */
    s.fall = vz < -250.0f && drop ? s.fall + 1 : 0;

    /* Jumps and landings (not while the chute is open, nor for the plane's own dips). */
    if(s.flying)
        s.air = false;
    else if(!s.chute)
    {
        if(!s.air && vz > 300.0f)
        {
            s.air = true;
            s.min_vz = 0.f;
            KIT_DETAIL(d, "vz %.0f", vz);
            Event("jump", d);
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
                    KIT_DETAIL(d, "fell at %.0f", s.min_vz);
                    Event(s.min_vz < -900.0f ? "landed_hard" : "landed", d);
                }
            }
        }
    }

    if(!s.chute)
    {
        /* Up here any fall is the jump: the wind must hit at once. */
        if((pos[2] > kHigh && vz < -150.0f && drop) || s.fall >= 20)
        {
            s.air = false;
            s.chute = true;
            KIT_DETAIL(d, "z %.0f vz %.0f", pos[2], vz);
            Event("parachute_jump_start", d);
            if(s.door)
                Event("plane_door_stop");
            if(s.flying)
                Event("flying_stop");
            s.door = s.flying = s.parked = false;
            return;
        }
    }
    else
    {
        if(vz > -50.0f)
        {
            s.chute = false;
            Event("parachute_jump_stop");
        }
        return;
    }

    if(s.flying || s.fast)
        return;
    if(s.sprint > 0)
    {
        if(speed < 500.0f)
        {
            if(--s.sprint <= 0)
                Event("sprint_stop");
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
                KIT_DETAIL(d, "speed %.0f", speed);
                Event("sprint_start", d);
            }
        }
        else if(s.sprint > -1)
            --s.sprint;
    }
}

const AmbxSpot kSpots[] = {
    /* mov [esi+2D0h], edi : player health */
    {0x5814A6, {0x89, 0xBE, 0xD0, 0x02, 0x00, 0x00}, 6, -1,
     {{AmbxOp::Store, EDI, &g_slot[M_HEALTH]}}},
    /* mov [esi+2D0h], eax : the player pawn, with its health */
    {0x581493, {0x89, 0x86, 0xD0, 0x02, 0x00, 0x00}, 6, -1,
     {{AmbxOp::Store, ESI, &g_slot[M_PAWN]}, {AmbxOp::Store, EAX, &g_slot[M_PAWN_HP]}}},
    /* push esi; mov esi, ecx; call : player gone */
    {0x5F3820, {0x56, 0x8B, 0xF1, 0xE8, 0x18, 0xFF, 0xFF, 0xFF}, 8, 3,
     {{AmbxOp::Zero, 0, &g_slot[M_PAWN]}}},
    /* mov [edi+5FCh], eax : ammo */
    {0x5B3EDA, {0x89, 0x87, 0xFC, 0x05, 0x00, 0x00}, 6, -1,
     {{AmbxOp::Store, EAX, &g_slot[M_AMMO]}}},
    /* mov [edi+600h], eax : weapon (ebx) and its type (edx) */
    {0x5B3EF4, {0x89, 0x87, 0x00, 0x06, 0x00, 0x00}, 6, -1,
     {{AmbxOp::Store, EBX, &g_slot[M_WEAPON]}, {AmbxOp::Store, EDX, &g_slot[M_WTYPE]}}},
    /* fld [esp+0Ch]; fst [edi+5Ch] : weapon XP */
    {0x5DF926, {0xD9, 0x44, 0x24, 0x0C, 0xD9, 0x57, 0x5C}, 7, -1,
     {{AmbxOp::StoreSt0, 0, &g_slot[M_XP]}}},
    /* cmp dword [esp+18h],0 : a controller that may not be there */
    {0x24242, {0x83, 0x7C, 0x24, 0x18, 0x00}, 5, -1, {{AmbxOp::Call, 0, nullptr, &MohaPad}}},
    /* push ebp; mov ebp,esp; and esp,-16 : one camera shake, one frame */
    {0x5DBEB0, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0}, 6, -1, {{AmbxOp::Call, 0, nullptr, &MohaShake}}},
    /* mov eax,fs:[0] : one playing animation, one frame */
    {0x252350, {0x64, 0xA1, 0x00, 0x00, 0x00, 0x00}, 6, -1, {{AmbxOp::Call, 0, nullptr, &MohaAnimation}}},
    /* push ebp; mov ebp,esp; and esp,-16 : a sound in an animation */
    {0x3F9900, {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0}, 6, -1, {{AmbxOp::Call, 0, nullptr, &MohaSound}}},
};
} // namespace

AMBX_KIT_EXPORT
{
    static AmbxKit s_kit = {AMBX_KIT_API, "moha", nullptr, &MohaTick, &MohaPicture};
    if(!HostOk(host))
        return nullptr;
    s_kit.build = "Steam 1203759352";
    if(!host->hook(kSpots, (int)(sizeof(kSpots) / sizeof(kSpots[0])), s_kit.build))
        return nullptr;
    return &s_kit;
}
