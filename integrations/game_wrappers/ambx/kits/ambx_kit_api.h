// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * A game kit teaches the amBX wrapper (winmm.dll) about one game. It lives beside the
 * wrapper in the game's folder:
 *
 *   ambx_kit\<game>.dll   finds the game's values and reports what happens
 *   ambx_kit\<game>.fx    how the game's own events and scenes feel (plain text)
 *
 * The kit only says WHAT happened ("hit, from the right, 12 metres"). How that feels
 * is the wrapper's job, so everything learned in one game works in the next.
 *
 * Rules: check the exact game build before anything else and return null if it is not
 * the one you know; the game then plays with the standard effects. Read memory only
 * through `read`. Never write to the game except through `hook`.
 *
 * Angles are radians from where the player looks: 0 ahead, + to the right.
 */
#ifndef OPENRGB_AMBX_KIT_API_H
#define OPENRGB_AMBX_KIT_API_H

#include <stddef.h>
#include <stdint.h>

#define AMBX_KIT_API 1

/* ---- Hooks (32-bit games) ------------------------------------------------------- */

/* x86 register numbers as used in ModRM. */
enum AmbxReg : uint8_t
{
    EAX = 0, ECX = 1, EDX = 2, EBX = 3, ESP = 4, EBP = 5, ESI = 6, EDI = 7,
};

/* The game's registers as pushad left them, for AmbxOp::Call. */
struct AmbxRegs
{
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
};
typedef void (*AmbxCaptureFn)(const AmbxRegs* r);

enum class AmbxOp : uint8_t
{
    None = 0,
    Store,    /* *slot = reg */
    Zero,     /* *slot = 0 */
    Count,    /* ++*slot */
    StoreSt0, /* *slot = st(0) as float bits (fst, no pop) */
    StoreXmm, /* *slot = low float of xmm<reg> */
    Call,     /* fn(&regs) on the game's thread: keep it tiny */
};

struct AmbxCapture
{
    AmbxOp op = AmbxOp::None;
    uint8_t reg = 0;
    volatile uint32_t* slot = nullptr; /* the kit's own variable */
    AmbxCaptureFn fn = nullptr;
};

/* One place in the game's code. The game's own instruction(s) run first, then the
 * captures, then the game goes on: it sees no difference. */
struct AmbxSpot
{
    uint32_t rva;    /* in the game's exe */
    uint8_t sig[12]; /* the whole instructions that must be there */
    uint8_t len;     /* bytes of them (>= 5) */
    int8_t call_at;  /* offset of an E8 / E9 rel32 inside sig, or -1 */
    AmbxCapture cap[3];
};

/* ---- What the wrapper offers ---------------------------------------------------- */

struct AmbxKitHost
{
    uint32_t api;      /* AMBX_KIT_API of the wrapper */
    uint8_t* base;     /* the game's exe in memory */
    const char* exe;   /* its file name, lower case */

    uint32_t (*now)(); /* milliseconds */
    int (*read)(const void* from, void* to, size_t bytes); /* 0 = not readable */

    /** All of them or none: 0 (and nothing touched) if any spot's bytes differ. */
    int (*hook)(const AmbxSpot* spots, int count, const char* build);

    /* Say what happened. Any thread. */
    void (*event)(const char* name, const char* detail); /* plays the event's effect; detail (may be null) is for the log */
    void (*note)(const char* text);                      /* raw values, for the log only */
    void (*log)(const char* tag, const char* text);

    /** Air of the player's own movement comes from here (kept for 2 s). */
    void (*wind_from)(float angle);

    /** The view shakes this frame: 1 = an ordinary blast, 0.1 = an idling truck. */
    void (*shake)(float strength);
    /** The same for a hit from `angle`; `began` on its first frame. */
    void (*hit_shake)(float strength, float angle, int began);
    /** Where the last hit's shooter stood: metres, radians up. Metres < 0 = not known. */
    void (*hit_range)(float metres, float rise);

    /** A scene of the .fx file is at this many seconds. Call every frame while it runs. */
    void (*scene)(const char* name, float seconds);
};

struct AmbxKit
{
    uint32_t api;      /* AMBX_KIT_API of the kit */
    const char* name;  /* short, for the log */
    const char* build; /* which build of the game it found */
    void (*tick)(uint32_t now);                      /* each frame the game shows, on its render thread */
    void (*picture)(float brightness, uint32_t now); /* each picture read, 0..1; may be null */
};

/** The one export, "AmbxKitStart": null when this is not a game build the kit knows. */
typedef const AmbxKit* (*AmbxKitStartFn)(const AmbxKitHost* host);
#define AMBX_KIT_EXPORT extern "C" __declspec(dllexport) const AmbxKit* AmbxKitStart(const AmbxKitHost* host)

#endif
