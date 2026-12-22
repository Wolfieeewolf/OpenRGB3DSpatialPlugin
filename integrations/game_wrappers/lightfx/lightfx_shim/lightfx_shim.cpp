// SPDX-License-Identifier: GPL-2.0-or-later
// LightFX 2.0 proxy: the 27 light positions → the same 9×3 room grid as amBX.

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "LFX2.h"
#include "../../common/gw_udp_emit.h"
#include "../../common/gw_capture_log.h"
#include "../../common/gw_source_name.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace
{

/* LightFX places lights in a 3×3×3 cube, light i = depth*9 + height*3 + side:
 * depth 0 nearest the user .. 2 farthest, height 0 low .. 2 high, side 0 left .. 2 right. */
constexpr unsigned kZones = 27;
constexpr unsigned kPlane = 9;
constexpr int kGridRows = 9; /* as amBX: top / middle / bottom, each north / centre / south */
constexpr int kGridCols = 3; /* west / centre / east */

/** What a game asked of one light. */
struct Zone
{
    LFX_COLOR primary{};
    LFX_COLOR secondary{};
    unsigned action = LFX_ACTION_COLOR;
    unsigned timing = 200;
    bool sent = false;         /* asked for since the last Update */
    bool set = false;          /* the game gave it a colour since the last Reset */
    std::uint64_t since = 0;   /* when the action began */
    std::uint64_t last_ms = 0; /* when the game last asked for it */
};

std::mutex g_mu;
bool g_init = false;
Zone g_staged[kZones]; /* what the game has set */
Zone g_live[kZones];   /* what its last Update made visible */
int g_timing = 200;    /* tempo of the next actions; SDK peers default to 200 ms */
unsigned g_picked = 0; /* lights the game has set apart from the rest */
unsigned char g_from[kZones]{}; /* whose colour each light shows: see FollowNearest */
bool g_animating = false;
std::uint64_t g_reset_ms = 0; /* a Reset still waiting for its Update */
unsigned g_session = 0;       /* ends the light thread of an earlier session */
constexpr std::uint64_t kKeepAliveMs = 250;
constexpr std::uint64_t kResetWaitMs = 100;
std::uint32_t g_last_grid[kZones]{};
std::uint64_t g_last_emit_ms = 0;
bool g_emit_valid = false;
char g_source[GwSource::kSourceBytes] = "lfx:";

#ifdef GW_DEV_LOG
#define GW_NOTE(...) __VA_ARGS__

struct Detail
{
    char text[128];
    template <typename... Args> explicit Detail(const char* fmt, Args... args)
    {
        std::snprintf(text, sizeof(text), fmt, args...);
    }
    operator const char*() const
    {
        return text;
    }
};

/* Research log: first use of each light / mask, never sampled, plus per-light totals at release. */
unsigned int g_seen_lights = 0;
unsigned int g_seen_masks[64]{};
unsigned g_seen_mask_count = 0;
unsigned long g_light_calls[kZones]{};
unsigned long g_frames_same = 0;  /* updates where every light held one colour */
unsigned long g_frames_mixed = 0; /* updates where lights differed */

void NoteFrame()
{
    bool mixed = false;
    for(unsigned i = 1; i < kZones && !mixed; ++i)
        mixed = std::memcmp(&g_staged[i].primary, &g_staged[0].primary, sizeof(LFX_COLOR)) != 0;
    if(!mixed)
    {
        ++g_frames_same;
        return;
    }
    if(g_frames_mixed++ < 8)
    {
        char line[480];
        int n = std::snprintf(line, sizeof(line), "mixed frame:");
        for(unsigned i = 0; i < kZones && n > 0 && n < (int)sizeof(line) - 20; ++i)
            n += std::snprintf(line + n, sizeof(line) - n, " %u=%u,%u,%u", i, g_staged[i].primary.red,
                               g_staged[i].primary.green, g_staged[i].primary.blue);
        GW_CAPTURE(LogApiAlways("LFX_MixedFrame", line));
    }
}

void NoteLight(const char* api, unsigned lightIndex, const char* detail)
{
    if(lightIndex >= kZones)
        return;
    ++g_light_calls[lightIndex];
    if(g_seen_lights & (1u << lightIndex))
        return;
    g_seen_lights |= 1u << lightIndex;
    GW_LOG_ALWAYS("LFX_NewLight", "%s first light=%u %s", api, lightIndex, detail ? detail : "");
}

void NoteMask(const char* api, unsigned int mask, const char* detail)
{
    for(unsigned i = 0; i < g_seen_mask_count; ++i)
        if(g_seen_masks[i] == mask)
            return;
    if(g_seen_mask_count < 64)
        g_seen_masks[g_seen_mask_count++] = mask;
    GW_LOG_ALWAYS("LFX_NewMask", "%s first %s", api, detail ? detail : "");
}

void LogLightTotals()
{
    char line[512];
    int n = std::snprintf(line, sizeof(line), "seen=0x%08X frames_same=%lu frames_mixed=%lu", g_seen_lights,
                          g_frames_same, g_frames_mixed);
    for(unsigned i = 0; i < kZones && n > 0 && n < (int)sizeof(line) - 16; ++i)
        if(g_light_calls[i])
            n += std::snprintf(line + n, sizeof(line) - n, " L%u=%lu", i, g_light_calls[i]);
    GW_CAPTURE(LogApiAlways("LFX_LightTotals", line));
}
#else
#define GW_NOTE(...) ((void)0)
#endif

void InitSourceName()
{
    GwSource::FromHostExe(g_source, "lfx:");
}

const char* Source()
{
    return g_source;
}

std::uint32_t ColorToRef(const LFX_COLOR& c)
{
    /* Brightness 0 = off (peers). */
    if(c.brightness == 0)
        return RGB(0, 0, 0);
    const unsigned br = c.brightness;
    const auto scale = [br](unsigned char v) -> int {
        return static_cast<int>((static_cast<unsigned>(v) * br + 127) / 255);
    };
    return RGB(scale(c.red), scale(c.green), scale(c.blue));
}

LFX_COLOR PackedToColor(unsigned int packed)
{
    LFX_COLOR c{};
    c.blue = static_cast<unsigned char>(packed & 0xFF);
    c.green = static_cast<unsigned char>((packed >> 8) & 0xFF);
    c.red = static_cast<unsigned char>((packed >> 16) & 0xFF);
    c.brightness = static_cast<unsigned char>((packed >> 24) & 0xFF);
    /* Packed RGB with brightness 0 and non-zero RGB → treat as full brightness. */
    if(c.brightness == 0 && (c.red | c.green | c.blue))
        c.brightness = 255;
    return c;
}

LFX_COLOR LerpColor(const LFX_COLOR& a, const LFX_COLOR& b, float t)
{
    if(t < 0.f)
        t = 0.f;
    if(t > 1.f)
        t = 1.f;
    const auto mix = [t](unsigned char x, unsigned char y) -> unsigned char {
        return static_cast<unsigned char>(x + (y - x) * t + 0.5f);
    };
    LFX_COLOR out{};
    out.red = mix(a.red, b.red);
    out.green = mix(a.green, b.green);
    out.blue = mix(a.blue, b.blue);
    out.brightness = mix(a.brightness, b.brightness);
    return out;
}

void ClearStaged()
{
    for(Zone& z : g_staged)
        z = Zone{};
}

/** Every position shows its own colour, as the SDK says. But games light the few places an
 *  Alienware PC has (World of Tanks its speakers, keyboard and logo; others only the near
 *  side), and a room has lights elsewhere. So a position the game never set, not even with
 *  LFX_ALL, shows the nearest one it does set: sooner across the depth of the room than at
 *  another height, and never one from the opposite side. */
void FollowNearest()
{
    for(int i = 0; i < (int)kZones; ++i)
    {
        g_from[i] = (unsigned char)i;
        if(g_live[i].set || (g_picked & (1u << i)) != 0)
            continue;
        int best = 1000;
        for(int j = 0; j < (int)kZones; ++j)
        {
            const int depth = i / 9 - j / 9, height = i % 9 / 3 - j % 9 / 3, side = i % 3 - j % 3;
            if((g_picked & (1u << j)) == 0 || side == 2 || side == -2)
                continue;
            const int far_off = depth * depth + 6 * height * height + 7 * side * side;
            if(far_off < best)
            {
                best = far_off;
                g_from[i] = (unsigned char)j;
            }
        }
    }
}

void Stage(unsigned int mask, unsigned int action, const LFX_COLOR& primary, const LFX_COLOR& secondary)
{
    for(unsigned i = 0; i < kZones; ++i)
    {
        if((mask & (1u << i)) == 0)
            continue;
        Zone& z = g_staged[i];
        z.primary = primary;
        z.secondary = secondary;
        z.action = action;
        z.timing = static_cast<unsigned>(g_timing);
        z.sent = z.set = true;
    }
    if(mask != LFX_ALL)
        g_picked |= mask;
}

/** Update: what was set becomes visible. An action asked for again and again (every
 *  frame) runs on; asked for anew after a pause it starts over. */
void Commit(std::uint64_t now)
{
    g_animating = false;
    for(unsigned i = 0; i < kZones; ++i)
    {
        Zone& set = g_staged[i];
        Zone& live = g_live[i];
        const bool same = set.action == live.action && set.timing == live.timing
                          && std::memcmp(&set.primary, &live.primary, sizeof(LFX_COLOR)) == 0
                          && std::memcmp(&set.secondary, &live.secondary, sizeof(LFX_COLOR)) == 0;
        if(!same || (set.sent && now - live.last_ms > 250))
        {
            live = set;
            live.since = now;
        }
        if(set.sent)
            live.last_ms = now;
        live.set = set.set;
        set.sent = false;
        g_animating = g_animating || live.action == LFX_ACTION_MORPH || live.action == LFX_ACTION_PULSE;
    }
    FollowNearest();
}

/** A morph goes over to the second colour once and stays; a pulse goes there and back
 *  for as long as it is set. */
LFX_COLOR ColorAt(const Zone& z, std::uint64_t now)
{
    if(z.action != LFX_ACTION_MORPH && z.action != LFX_ACTION_PULSE)
        return z.primary;
    const float t = static_cast<float>(now - z.since) / static_cast<float>(std::max(1u, z.timing));
    if(z.action == LFX_ACTION_MORPH)
        return LerpColor(z.primary, z.secondary, t);
    const float phase = std::fmod(t, 2.f);
    return LerpColor(z.primary, z.secondary, phase < 1.f ? phase : 2.f - phase);
}

void EmitLocked()
{
    const std::uint64_t now = GetTickCount64();
    std::uint32_t grid[kZones];
    for(unsigned i = 0; i < kZones; ++i)
    {
        const unsigned depth = i / kPlane, height = (i % kPlane) / 3, side = i % 3;
        grid[(2 - height) * 9 + (2 - depth) * 3 + side] = ColorToRef(ColorAt(g_live[g_from[i]], now));
    }
    if(g_emit_valid && (now - g_last_emit_ms) < kKeepAliveMs && std::memcmp(grid, g_last_grid, sizeof(grid)) == 0)
        return;
    std::memcpy(g_last_grid, grid, sizeof(grid));
    g_emit_valid = true;
    g_last_emit_ms = now;

    GW_CAPTURE(LogGrid("LightFX", 0, grid, kGridRows, kGridCols));
    GwUdp::SetDeviceGridColorRef(GwUdp::DeviceId::Keyboard, grid, kGridRows, kGridCols, Source());
    GwUdp::FlushDevices(Source());
}

/* Runs fades and pulses between the game's Updates, and turns the lights off after a
 * Reset without one (Race The Sun does that when you die). Many games Reset, paint and
 * Update every frame, so a Reset alone must not flash black. */
DWORD WINAPI LightThread(void* arg)
{
    const unsigned session = static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(arg));
    for(;;)
    {
        Sleep(30);
        std::lock_guard<std::mutex> lock(g_mu);
        if(!g_init || session != g_session)
            return 0;
        const std::uint64_t now = GetTickCount64();
        if(g_reset_ms != 0 && now - g_reset_ms > kResetWaitMs)
        {
            g_reset_ms = 0;
            for(Zone& z : g_live)
                z = Zone{};
            g_animating = false;
            g_emit_valid = false;
            EmitLocked();
        }
        else if(g_animating)
            EmitLocked();
    }
}

/* Some games choose colours by a light's name (Hacknet: "keyboard", "middle", "status"),
 * so the near side is named as on an Alienware laptop. Every name is different: games
 * also use them as keys. */
constexpr const char* kLightNames[kZones] = {
    "Left Speaker",      "Touchpad",            "Right Speaker",
    "Keyboard Left",     "Keyboard Middle",     "Keyboard Right",
    "Status LEDs Left",  "Status LEDs",         "Status LEDs Right",
    "Centre Lower Left", "Centre Lower",        "Centre Lower Right",
    "Centre Left",       "Centre",              "Centre Right",
    "Centre Upper Left", "Centre Upper",        "Centre Upper Right",
    "Rear Lower Left",   "Alienware Logo",      "Rear Lower Right",
    "Rear Left",         "Rear",                "Rear Right",
    "Rear Upper Left",   "Rear Upper",          "Rear Upper Right",
};

LFX_POSITION IndexToPosition(unsigned lightIndex)
{
    const unsigned plane = lightIndex / 9;
    const unsigned within = lightIndex % 9;
    const unsigned height = within / 3;
    const unsigned lr = within % 3;
    LFX_POSITION p{};
    p.x = static_cast<unsigned char>(lr * 127);
    p.y = static_cast<unsigned char>(height * 127);
    p.z = static_cast<unsigned char>((2 - plane) * 127);
    return p;
}

bool ValidLight(unsigned deviceIndex, unsigned lightIndex)
{
    return g_init && deviceIndex == 0 && lightIndex < kZones;
}

LFX_RESULT CopyDesc(char* dst, unsigned dstSize, const char* text)
{
    if(!dst || dstSize == 0)
        return LFX_ERROR_BUFFSIZE;
    const std::size_t need = std::strlen(text) + 1;
    if(dstSize < need)
        return LFX_ERROR_BUFFSIZE;
    std::memcpy(dst, text, need);
    return LFX_SUCCESS;
}

} // namespace

extern "C" {

LFX_RESULT STDCALL LFX_Initialize()
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(g_init)
        return LFX_SUCCESS;
    InitSourceName();
    g_init = true;
    g_emit_valid = false;
    ClearStaged();
    for(Zone& z : g_live)
        z = Zone{};
    g_animating = false;
    g_picked = 0;
    FollowNearest();
    g_reset_ms = 0;
    GW_CAPTURE(BeginSession());
    GW_CAPTURE(LogApi("LFX_Initialize", Source()));
    if(HANDLE h = CreateThread(nullptr, 0, &LightThread, reinterpret_cast<void*>(static_cast<std::uintptr_t>(++g_session)), 0, nullptr))
        CloseHandle(h);
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_Release()
{
    std::lock_guard<std::mutex> lock(g_mu);
    GW_CAPTURE(LogApi("LFX_Release", "ok"));
    GW_NOTE(LogLightTotals());
    GwUdp::PushEndSession(Source());
    GW_CAPTURE(EndSession());
    g_init = false;
    g_emit_valid = false;
    ClearStaged();
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_Reset()
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return LFX_ERROR_NOINIT;
    ClearStaged();
    g_reset_ms = GetTickCount64(); /* dark if no Update follows: LightThread */
    GW_CAPTURE(LogApi("LFX_Reset", "ok"));
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_Update()
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return LFX_ERROR_NOINIT;
    GW_CAPTURE(LogApi("LFX_Update", "ok"));
    GW_NOTE(NoteFrame());
    g_reset_ms = 0;
    Commit(GetTickCount64());
    EmitLocked();
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_UpdateDefault()
{
    return LFX_Update();
}

LFX_RESULT STDCALL LFX_GetNumDevices(unsigned int* const numDevices)
{
    if(!numDevices)
        return LFX_FAILURE;
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return LFX_ERROR_NOINIT;
    *numDevices = 1;
    GW_CAPTURE(LogApiAlways("LFX_GetNumDevices", "1"));
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_GetDeviceDescription(const unsigned int index,
                                           char* const description,
                                           const unsigned int descriptionSize,
                                           unsigned char* const deviceType)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return LFX_ERROR_NOINIT;
    if(index != 0)
        return LFX_ERROR_NODEVS;
    const LFX_RESULT r = CopyDesc(description, descriptionSize, "OpenRGB LightFX");
    if(r != LFX_SUCCESS)
        return r;
    if(deviceType)
        *deviceType = LFX_DEVTYPE_DESKTOP;
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_GetNumLights(const unsigned int deviceIndex, unsigned int* const numLights)
{
    if(!numLights)
        return LFX_FAILURE;
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return LFX_ERROR_NOINIT;
    if(deviceIndex != 0)
        return LFX_ERROR_NODEVS;
    *numLights = kZones;
    GW_CAPTURE(LogApiAlways("LFX_GetNumLights", "27"));
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_GetLightDescription(const unsigned int deviceIndex,
                                          const unsigned int lightIndex,
                                          char* const description,
                                          const unsigned int descriptionSize)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return LFX_ERROR_NOINIT;
    if(deviceIndex != 0)
        return LFX_ERROR_NODEVS;
    if(lightIndex >= kZones)
        return LFX_ERROR_NOLIGHTS;
    GW_LOG_ALWAYS("LFX_GetLightDescription", "%s", kLightNames[lightIndex]);
    return CopyDesc(description, descriptionSize, kLightNames[lightIndex]);
}

LFX_RESULT STDCALL LFX_GetLightLocation(const unsigned int deviceIndex,
                                       const unsigned int lightIndex,
                                       PLFX_POSITION const location)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!ValidLight(deviceIndex, lightIndex) || !location)
        return g_init ? (deviceIndex != 0 ? LFX_ERROR_NODEVS : LFX_ERROR_NOLIGHTS) : LFX_ERROR_NOINIT;
    *location = IndexToPosition(lightIndex);
    GW_LOG_ALWAYS("LFX_GetLightLocation", "light=%u x=%u y=%u z=%u", lightIndex, location->x, location->y, location->z);
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_GetLightColor(const unsigned int deviceIndex,
                                    const unsigned int lightIndex,
                                    PLFX_COLOR const color)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!ValidLight(deviceIndex, lightIndex) || !color)
        return g_init ? (deviceIndex != 0 ? LFX_ERROR_NODEVS : LFX_ERROR_NOLIGHTS) : LFX_ERROR_NOINIT;
    *color = g_staged[lightIndex].primary;
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_SetLightColor(const unsigned int deviceIndex,
                                    const unsigned int lightIndex,
                                    const PLFX_COLOR color)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!ValidLight(deviceIndex, lightIndex) || !color)
        return g_init ? LFX_FAILURE : LFX_ERROR_NOINIT;
    Stage(1u << lightIndex, LFX_ACTION_COLOR, *color, LFX_COLOR{});
    GW_LOG("LFX_SetLightColor", "dev=%u light=%u rgb=%u,%u,%u a=%u", deviceIndex, lightIndex, color->red, color->green, color->blue, color->brightness);
    GW_NOTE(NoteLight("LFX_SetLightColor", lightIndex, Detail("dev=%u light=%u rgb=%u,%u,%u a=%u", deviceIndex, lightIndex, color->red, color->green, color->blue, color->brightness)));
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_Light(const unsigned int locationMask, const unsigned int packedColor)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return LFX_ERROR_NOINIT;
    if((locationMask & LFX_ALL) == 0)
        return LFX_ERROR_NOLIGHTS;
    Stage(locationMask & LFX_ALL, LFX_ACTION_COLOR, PackedToColor(packedColor), LFX_COLOR{});
    GW_LOG("LFX_Light", "mask=0x%08X color=0x%08X", locationMask, packedColor);
    GW_NOTE(NoteMask("LFX_Light", locationMask & LFX_ALL, Detail("mask=0x%08X color=0x%08X", locationMask, packedColor)));
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_SetLightActionColor(const unsigned int deviceIndex,
                                          const unsigned int lightIndex,
                                          const unsigned int actionType,
                                          const PLFX_COLOR color)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!ValidLight(deviceIndex, lightIndex) || !color)
        return g_init ? LFX_FAILURE : LFX_ERROR_NOINIT;
    LFX_COLOR black{};
    Stage(1u << lightIndex, actionType, *color, black);
    GW_LOG("LFX_SetLightActionColor", "dev=%u light=%u action=%u rgb=%u,%u,%u", deviceIndex, lightIndex, actionType, color->red, color->green, color->blue);
    GW_NOTE(NoteLight("LFX_SetLightActionColor", lightIndex, Detail("dev=%u light=%u action=%u rgb=%u,%u,%u", deviceIndex, lightIndex, actionType, color->red, color->green, color->blue)));
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_SetLightActionColorEx(const unsigned int deviceIndex,
                                            const unsigned int lightIndex,
                                            const unsigned int actionType,
                                            const PLFX_COLOR primary,
                                            const PLFX_COLOR secondary)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!ValidLight(deviceIndex, lightIndex) || !primary)
        return g_init ? LFX_FAILURE : LFX_ERROR_NOINIT;
    LFX_COLOR sec{};
    if(secondary)
        sec = *secondary;
    Stage(1u << lightIndex, actionType, *primary, sec);
    GW_LOG("LFX_SetLightActionColorEx", "dev=%u light=%u action=%u", deviceIndex, lightIndex, actionType);
    GW_NOTE(NoteLight("LFX_SetLightActionColorEx", lightIndex, Detail("dev=%u light=%u action=%u", deviceIndex, lightIndex, actionType)));
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_ActionColor(const unsigned int locationMask,
                                  const unsigned int actionType,
                                  const unsigned int packedColor)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return LFX_ERROR_NOINIT;
    if((locationMask & LFX_ALL) == 0)
        return LFX_ERROR_NOLIGHTS;
    LFX_COLOR black{};
    Stage(locationMask & LFX_ALL, actionType, PackedToColor(packedColor), black);
    GW_LOG("LFX_ActionColor", "mask=0x%08X action=%u color=0x%08X", locationMask, actionType, packedColor);
    GW_NOTE(NoteMask("LFX_ActionColor", locationMask & LFX_ALL, Detail("mask=0x%08X action=%u color=0x%08X", locationMask, actionType, packedColor)));
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_ActionColorEx(const unsigned int locationMask,
                                    const unsigned int actionType,
                                    const unsigned int packedPrimary,
                                    const unsigned int packedSecondary)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return LFX_ERROR_NOINIT;
    if((locationMask & LFX_ALL) == 0)
        return LFX_ERROR_NOLIGHTS;
    Stage(locationMask & LFX_ALL, actionType, PackedToColor(packedPrimary), PackedToColor(packedSecondary));
    GW_LOG("LFX_ActionColorEx", "mask=0x%08X action=%u p=0x%08X s=0x%08X", locationMask, actionType, packedPrimary, packedSecondary);
    GW_NOTE(NoteMask("LFX_ActionColorEx", locationMask & LFX_ALL, Detail("mask=0x%08X action=%u p=0x%08X s=0x%08X", locationMask, actionType, packedPrimary, packedSecondary)));
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_SetTiming(const int timing)
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_timing = timing < 1 ? 1 : (timing > 10000 ? 10000 : timing);
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_GetVersion(char* const version, const unsigned int versionSize)
{
    return CopyDesc(version, versionSize, "2.2.0.0");
}

} // extern "C"

#ifdef _WIN32
BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    /* Loader lock: no sockets/files/locks. Session lives in Initialize/Release. */
    if(reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(module);
        HMODULE pinned = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           reinterpret_cast<LPCWSTR>(&DllMain),
                           &pinned);
#ifdef GW_DEV_LOG
        if(GetEnvironmentVariableA("OPENRGB_GW_CAPTURE", nullptr, 0) == 0)
            SetEnvironmentVariableA("OPENRGB_GW_CAPTURE", "sampled");
#endif
    }
    return TRUE;
}
#endif
