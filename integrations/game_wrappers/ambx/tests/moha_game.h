// SPDX-License-Identifier: GPL-2.0-or-later
// A make-believe Medal of Honor: Airborne: an empty image with only the few
// instructions the kit hooks, and the objects it reads. 32-bit only.
#pragma once
#include "fake_clock.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace FakeMoha
{
constexpr float kPi = 3.14159265f;
inline std::uint8_t* image = nullptr;
inline std::uint32_t engine[0x100], players[4], player[0x40], controller[0x200], pawn[0x200], foe[0x200], foe_ctl[0x200];
inline std::uint8_t anim[0x200], anim_data[0x100], weapon[0x800], xp_obj[0x100];

inline std::uint32_t P(const void* p) { return (std::uint32_t)(std::uintptr_t)p; }

inline void Put(std::uint32_t rva, const char* hex)
{
    for(int i = 0; hex[i]; i += 2)
    {
        unsigned v = 0;
        sscanf_s(hex + i, "%2x", &v);
        image[rva + i / 2] = (std::uint8_t)v;
    }
}

inline void Build()
{
    image = (std::uint8_t*)VirtualAlloc(nullptr, 0xE00000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    /* each spot's own instruction(s), then a return */
    Put(0x5814A6, "89BED0020000C3");
    Put(0x581493, "8986D0020000C3");
    Put(0x5F3820, "568BF1E818FFFFFF5EC3");
    Put(0x5F3740, "C3");
    Put(0x5B3EDA, "8987FC050000C3");
    Put(0x5B3EF4, "898700060000C3");
    Put(0x5DF926, "D944240CD9575CDDD8C3");
    Put(0x24242, "837C241800C3");
    Put(0x5DBEB0, "558BEC83E4F0C9C3");
    Put(0x252350, "64A100000000C3");
    Put(0x3F9900, "558BEC83E4F0C9C20400");
}

/* A soldier in the world, never hit. */
inline void Spawn(float x, float y, float z)
{
    *(std::uint32_t*)(image + 0xDDD964) = P(engine);
    engine[0x2A8 / 4] = 1;
    engine[0x2A4 / 4] = P(players);
    players[0] = P(player);
    player[0x40 / 4] = P(controller);
    controller[0x1E0 / 4] = P(pawn);
    pawn[0] = P(image) + 0xC71C60;
    pawn[0x2D0 / 4] = 600;
    pawn[0x390 / 4] = P(foe_ctl);
    foe_ctl[0x1E0 / 4] = P(foe);
    float* p = (float*)&pawn[0xE8 / 4];
    p[0] = x, p[1] = y, p[2] = z;
}
inline float* Pos() { return (float*)&pawn[0xE8 / 4]; }
inline void Face(int yaw) { ((std::int32_t*)pawn)[0xF8 / 4] = yaw; }
inline void Health(int h) { pawn[0x2D0 / 4] = (std::uint32_t)h; }

/* The shooter: degrees to the right of where we look, metres away, metres up. */
inline void Foe(float deg, float metres, float up)
{
    const float a = deg * kPi / 180.f + (float)(((std::int32_t*)pawn)[0xF8 / 4] & 0xFFFF) * 2.f * kPi / 65536.f;
    const float* p = Pos();
    float* q = (float*)&foe[0xE8 / 4];
    q[0] = p[0] + std::cos(a) * metres * 100.f;
    q[1] = p[1] + std::sin(a) * metres * 100.f;
    q[2] = p[2] + up * 100.f;
}

/* One frame of one camera shake. */
inline void Shake(float left, float length, float x, float y, float z, float shift)
{
    const float s[27]{left, length, x, y, z, 10, 10, 25, 0, 0, 0, 0, 0, shift * 3, shift * 5};
    ((void(__cdecl*)(float, const float*, void*))(image + 0x5DBEB0))(.016f, s, nullptr);
}
inline void HitShake(float deg, float left, float length)
{
    Shake(left, length, 2000 * std::cos(deg * kPi / 180), 0, 2000 * std::sin(deg * kPi / 180), 0);
}

/* One frame of a playing animation. */
inline void Animate(float at, float length, unsigned groups, unsigned flags = 2)
{
    *(unsigned*)(anim + 0x100) = flags;
    *(float*)(anim + 0x118) = at;
    *(void**)(anim + 0x12C) = anim_data;
    *(float*)(anim_data + 0x90) = length;
    *(unsigned*)(anim_data + 0x9C) = groups;
    void* fn = image + 0x252350;
    __asm {
        lea ecx, anim
        call fn
    }
}

/* The game's table of names: gives an object one. */
inline void Name(std::uint32_t* object, const char* name)
{
    static std::uint32_t names[8];
    static wchar_t entry[8][80];
    static int next = 0;
    const int id = next++ % 8;
    for(int i = 0; i < 71; ++i)
        entry[id][8 + i] = i <= (int)std::strlen(name) ? (wchar_t)name[i] : 0;
    names[id] = P(entry[id]);
    *(std::uint32_t*)(image + 0xDF4A54) = P(names);
    object[0x2C / 4] = (std::uint32_t)id;
}

/* The gun in the player's hands. */
inline void Hold(const char* gun)
{
    static std::uint32_t held[0x20], kind[0x20];
    Name(kind, gun);
    held[0x34 / 4] = P(kind);
    pawn[0x3A4 / 4] = P(held);
}

/* An animation on `owner` plays the sound `name`. */
inline void Sound(const char* name, const void* owner)
{
    static std::uint32_t cue[0x20], notify[0x20], body[0x20], node[0x20];
    Name(cue, name);
    notify[0x3C / 4] = P(cue);
    node[0x3C / 4] = P(body);
    body[0x4C / 4] = P(owner);
    void* fn = image + 0x3F9900;
    __asm {
        lea eax, node
        push eax
        lea ecx, notify
        call fn
    }
}

inline void Weapon(unsigned kind, int ammo)
{
    void *f1 = image + 0x5B3EDA, *f2 = image + 0x5B3EF4;
    void* w = weapon + kind * 8;
    __asm {
        pushad
        lea edi, weapon
        mov eax, ammo
        push edi
        call f1
        pop edi
        mov ebx, w
        mov edx, kind
        call f2
        popad
    }
}

inline void WeaponXp(float xp)
{
    void* fn = image + 0x5DF926;
    __asm {
        push edi
        lea edi, xp_obj
        push xp
        push 0
        push 0
        call fn
        add esp, 12
        pop edi
    }
}
} // namespace FakeMoha
