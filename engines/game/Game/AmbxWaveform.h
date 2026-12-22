// SPDX-License-Identifier: GPL-2.0-or-later
// Compact rumble waveform ids for AmbxAux (wire + snapshot). The game wrappers repo has the same
// ids (ambx/cube/ambx_waveform.h): add at the end, in both.

#ifndef OPENRGB_AMBX_WAVEFORM_H
#define OPENRGB_AMBX_WAVEFORM_H

#include <cstdint>
#include <cstring>

namespace AmbxWave
{

/* Stable wire ids — append only; 0 = none. */
enum Id : std::uint8_t
{
    None = 0,
    Hit = 1,
    Thud = 2,
    Explosion = 3,
    Shot = 4,
    Road = 5,
    Soft = 6,
    Hard = 7,
    Quake = 8,
    Engine = 9,
    Crash = 10,
    Boing = 11,
    Rattle = 12,
    Thunder = 13,
    Other = 255,
};

inline Id FromName(const char* name)
{
    if(!name || !name[0])
        return None;
    const char* p = name;
    if(p[0] == 'a' || p[0] == 'A')
    {
        if((p[1] == 'm' || p[1] == 'M') && (p[2] == 'b' || p[2] == 'B') && (p[3] == 'x' || p[3] == 'X')
           && p[4] == '_')
            p += 5;
    }
    auto is = [&](const char* lit) -> bool {
        const char* a = p;
        const char* b = lit;
        while(*a && *b)
        {
            const char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a - 'A' + 'a') : *a;
            const char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b - 'A' + 'a') : *b;
            if(ca != cb)
                return false;
            ++a;
            ++b;
        }
        return *a == 0 && *b == 0;
    };
    if(is("hit"))
        return Hit;
    if(is("thud"))
        return Thud;
    if(is("explosion"))
        return Explosion;
    if(is("shot"))
        return Shot;
    if(is("road"))
        return Road;
    if(is("soft"))
        return Soft;
    if(is("hard"))
        return Hard;
    if(is("quake"))
        return Quake;
    if(is("engine"))
        return Engine;
    if(is("crash"))
        return Crash;
    if(is("boing"))
        return Boing;
    if(is("rattle"))
        return Rattle;
    if(is("thunder"))
        return Thunder;
    return Other;
}

inline const char* ToName(Id id)
{
    switch(id)
    {
        case Hit: return "amBX_hit";
        case Thud: return "amBX_thud";
        case Explosion: return "amBX_explosion";
        case Shot: return "amBX_shot";
        case Road: return "amBX_road";
        case Soft: return "amBX_soft";
        case Hard: return "amBX_hard";
        case Quake: return "amBX_quake";
        case Engine: return "amBX_engine";
        case Crash: return "amBX_crash";
        case Boing: return "amBX_boing";
        case Rattle: return "amBX_rattle";
        case Thunder: return "amBX_thunder";
        case Other: return "amBX_other";
        case None:
        default: return "";
    }
}

} // namespace AmbxWave

#endif
