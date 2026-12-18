// SPDX-License-Identifier: GPL-2.0-only
// LightFX 2.0 proxy → GW01 Keyboard DeviceGrid (27-zone cube → 9×3 amBX layout).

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
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace
{

constexpr unsigned kZones = 27;
constexpr int kGridRows = 9; /* AmbxCube: height × 3×3 compass */
constexpr int kGridCols = 3;
constexpr int kGridCells = kGridRows * kGridCols;

std::mutex g_mu;
bool g_init = false;
LFX_COLOR g_zone[kZones]{};
LFX_COLOR g_action_primary[kZones]{};
LFX_COLOR g_action_secondary[kZones]{};
unsigned int g_action_type[kZones]{}; /* 0 none, MORPH, PULSE, COLOR */
int g_timing = 200; /* SDK peers default ~200 ms */
unsigned int g_touched = 0;
constexpr unsigned int kFrontPlaneMask = 0x1FFu;
constexpr std::uint64_t kKeepAliveMs = 250;
std::uint32_t g_last_grid[kGridCells]{};
std::uint64_t g_last_emit_ms = 0;
bool g_emit_valid = false;
char g_source[GwSource::kSourceBytes] = "lfx:";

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

void ClearZones()
{
    std::memset(g_zone, 0, sizeof(g_zone));
    std::memset(g_action_primary, 0, sizeof(g_action_primary));
    std::memset(g_action_secondary, 0, sizeof(g_action_secondary));
    std::memset(g_action_type, 0, sizeof(g_action_type));
    g_touched = 0;
}

void PaintMask(unsigned int locationMask, const LFX_COLOR& color)
{
    for(unsigned i = 0; i < kZones; ++i)
    {
        if(locationMask & (1u << i))
        {
            g_zone[i] = color;
            g_action_type[i] = 0;
        }
    }
    g_touched |= locationMask;
}

void SetActionMask(unsigned int locationMask,
                   unsigned int actionType,
                   const LFX_COLOR& primary,
                   const LFX_COLOR& secondary)
{
    for(unsigned i = 0; i < kZones; ++i)
    {
        if((locationMask & (1u << i)) == 0)
            continue;
        g_action_type[i] = actionType;
        g_action_primary[i] = primary;
        g_action_secondary[i] = secondary;
        if(actionType == LFX_ACTION_COLOR || actionType == 0)
        {
            g_zone[i] = primary;
            g_action_type[i] = 0;
        }
    }
    g_touched |= locationMask;
}

void TickActionsLocked(std::uint64_t now_ms)
{
    const int period = std::max(1, g_timing);
    for(unsigned i = 0; i < kZones; ++i)
    {
        const unsigned t = g_action_type[i];
        if(t != LFX_ACTION_MORPH && t != LFX_ACTION_PULSE)
            continue;
        const unsigned phase = static_cast<unsigned>((now_ms / static_cast<std::uint64_t>(period)) % 2ull);
        const float frac = static_cast<float>((now_ms % static_cast<std::uint64_t>(period))) /
                           static_cast<float>(period);
        if(t == LFX_ACTION_MORPH)
        {
            /* Oscillate primary↔secondary over timing (ambient morph). */
            g_zone[i] = (phase == 0)
                            ? LerpColor(g_action_primary[i], g_action_secondary[i], frac)
                            : LerpColor(g_action_secondary[i], g_action_primary[i], frac);
        }
        else
        {
            /* Pulse: primary↔secondary each timing period. */
            g_zone[i] = (phase == 0)
                            ? LerpColor(g_action_primary[i], g_action_secondary[i], frac)
                            : LerpColor(g_action_secondary[i], g_action_primary[i], frac);
        }
    }
}

/* LightFX plane×height×lr → amBX 9×3 (Front→S, Rear→N, Upper→layer 0). */
int ZoneToCubeIndex(unsigned zone)
{
    if(zone >= kZones)
        return -1;
    const unsigned plane = zone / 9;
    const unsigned within = zone % 9;
    const unsigned height = within / 3;
    const unsigned lr = within % 3;
    const int layer = 2 - static_cast<int>(height);
    const int compass_row = (plane == 0) ? 2 : (plane == 1 ? 1 : 0);
    return layer * 9 + compass_row * 3 + static_cast<int>(lr);
}

void ZonesToGrid(std::uint32_t* out27)
{
    std::memset(out27, 0, sizeof(std::uint32_t) * static_cast<size_t>(kGridCells));
    /* Front-only masks (e.g. Race The Sun 0x1FF) mean whole device — mirror to mid/rear. */
    const bool front_only = (g_touched & kFrontPlaneMask) != 0 && (g_touched & ~kFrontPlaneMask) == 0;

    for(unsigned i = 0; i < kZones; ++i)
    {
        const LFX_COLOR& c = front_only ? g_zone[i % 9] : g_zone[i];
        const int idx = ZoneToCubeIndex(i);
        if(idx >= 0 && idx < kGridCells)
            out27[idx] = ColorToRef(c);
    }
}

void EmitLocked()
{
    TickActionsLocked(GetTickCount64());

    std::uint32_t grid[kGridCells]{};
    ZonesToGrid(grid);

    const std::uint64_t now = GetTickCount64();
    if(g_emit_valid && (now - g_last_emit_ms) < kKeepAliveMs &&
       std::memcmp(g_last_grid, grid, sizeof(grid)) == 0)
        return;
    std::memcpy(g_last_grid, grid, sizeof(grid));
    g_emit_valid = true;
    g_last_emit_ms = now;

    GwCapture::LogGrid("Keyboard", 0, grid, kGridRows, kGridCols);
    GwUdp::SetDeviceGridColorRef(
        GwUdp::DeviceId::Keyboard, grid, kGridRows, kGridCols, Source());
    GwUdp::FlushDevices(Source());
}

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
    ClearZones();
    GwCapture::BeginSession();
    GwCapture::LogApi("LFX_Initialize", Source());
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_Release()
{
    std::lock_guard<std::mutex> lock(g_mu);
    GwCapture::LogApi("LFX_Release", "ok");
    GwUdp::PushEndSession(Source());
    GwCapture::EndSession();
    g_init = false;
    g_emit_valid = false;
    ClearZones();
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_Reset()
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return LFX_ERROR_NOINIT;
    ClearZones();
    /* Games (e.g. Race the Sun death) call Reset without a following Update — push a
     * black cube so the bridge / UI grid do not keep the last wash. */
    g_emit_valid = false;
    EmitLocked();
    GwCapture::LogApi("LFX_Reset", "ok");
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_Update()
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return LFX_ERROR_NOINIT;
    GwCapture::LogApi("LFX_Update", "ok");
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
    char buf[32];
    std::snprintf(buf, sizeof(buf), "Zone %u", lightIndex);
    return CopyDesc(description, descriptionSize, buf);
}

LFX_RESULT STDCALL LFX_GetLightLocation(const unsigned int deviceIndex,
                                       const unsigned int lightIndex,
                                       PLFX_POSITION const location)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!ValidLight(deviceIndex, lightIndex) || !location)
        return g_init ? (deviceIndex != 0 ? LFX_ERROR_NODEVS : LFX_ERROR_NOLIGHTS) : LFX_ERROR_NOINIT;
    *location = IndexToPosition(lightIndex);
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_GetLightColor(const unsigned int deviceIndex,
                                    const unsigned int lightIndex,
                                    PLFX_COLOR const color)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!ValidLight(deviceIndex, lightIndex) || !color)
        return g_init ? (deviceIndex != 0 ? LFX_ERROR_NODEVS : LFX_ERROR_NOLIGHTS) : LFX_ERROR_NOINIT;
    *color = g_zone[lightIndex];
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_SetLightColor(const unsigned int deviceIndex,
                                    const unsigned int lightIndex,
                                    const PLFX_COLOR color)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!ValidLight(deviceIndex, lightIndex) || !color)
        return g_init ? LFX_FAILURE : LFX_ERROR_NOINIT;
    g_zone[lightIndex] = *color;
    g_action_type[lightIndex] = 0;
    g_touched |= 1u << lightIndex;
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_Light(const unsigned int locationMask, const unsigned int packedColor)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!g_init)
        return LFX_ERROR_NOINIT;
    if((locationMask & LFX_ALL) == 0)
        return LFX_ERROR_NOLIGHTS;
    PaintMask(locationMask & LFX_ALL, PackedToColor(packedColor));
    char detail[80];
    std::snprintf(detail, sizeof(detail), "mask=0x%08X color=0x%08X", locationMask, packedColor);
    GwCapture::LogApi("LFX_Light", detail);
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
    SetActionMask(1u << lightIndex, actionType, *color, black);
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
    SetActionMask(1u << lightIndex, actionType, *primary, sec);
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
    SetActionMask(locationMask & LFX_ALL, actionType, PackedToColor(packedColor), black);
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
    SetActionMask(locationMask & LFX_ALL,
                  actionType,
                  PackedToColor(packedPrimary),
                  PackedToColor(packedSecondary));
    char detail[96];
    std::snprintf(detail,
                  sizeof(detail),
                  "mask=0x%08X action=%u p=0x%08X s=0x%08X",
                  locationMask,
                  actionType,
                  packedPrimary,
                  packedSecondary);
    GwCapture::LogApi("LFX_ActionColorEx", detail);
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
        if(GetEnvironmentVariableA("OPENRGB_GW_CAPTURE", nullptr, 0) == 0)
            SetEnvironmentVariableA("OPENRGB_GW_CAPTURE", "sampled");
    }
    return TRUE;
}
#endif
