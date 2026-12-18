// SPDX-License-Identifier: GPL-2.0-only
// Dell / Alienware LightFX 2.0 proxy → GW01 DeviceGrid + capture log.
//
// Presents one virtual desktop with 27 lights (LightFX location cube).
// LFX_Light / SetLightColor stage colours; LFX_Update emits a 9×3 Keyboard
// DeviceGrid matching the amBX cube layout so the capture effect room radar
// works. Morph/pulse actions paint the primary colour (best-effort).

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "LFX2.h"
#include "../../common/gw_udp_emit.h"
#include "../../common/gw_capture_log.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace
{

constexpr unsigned kZones = 27;
/** Same layout as AmbxCube: height layers × 3×3 compass → 9×3 DeviceGrid. */
constexpr int kGridRows = 9;
constexpr int kGridCols = 3;
constexpr int kGridCells = kGridRows * kGridCols;

std::mutex g_mu;
bool g_init = false;
LFX_COLOR g_zone[kZones]{};
int g_timing = 50;
/** Lights the game has addressed since the last Reset/Initialize (bit per zone). */
unsigned int g_touched = 0;
constexpr unsigned int kFrontPlaneMask = 0x1FFu;
constexpr std::uint64_t kKeepAliveMs = 250;
std::uint32_t g_last_grid[kGridCells]{};
std::uint64_t g_last_emit_ms = 0;
bool g_emit_valid = false;
char g_source[24] = "lfx:";

void InitSourceName()
{
#ifdef _WIN32
    wchar_t path_w[MAX_PATH]{};
    if(GetModuleFileNameW(nullptr, path_w, MAX_PATH) == 0)
        return;
    const wchar_t* base = path_w;
    for(const wchar_t* p = path_w; *p; ++p)
    {
        if(*p == L'\\' || *p == L'/')
            base = p + 1;
    }
    char utf8[MAX_PATH]{};
    if(WideCharToMultiByte(CP_UTF8, 0, base, -1, utf8, (int)sizeof(utf8), nullptr, nullptr) <= 0)
        return;
    std::snprintf(g_source, sizeof(g_source), "lfx:%s", utf8);
#endif
}

const char* Source()
{
    return g_source;
}

std::uint32_t ColorToRef(const LFX_COLOR& c)
{
    const unsigned br = c.brightness ? c.brightness : 255;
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
    if(c.brightness == 0 && (c.red | c.green | c.blue))
        c.brightness = 255;
    return c;
}

void ClearZones()
{
    std::memset(g_zone, 0, sizeof(g_zone));
    g_touched = 0;
}

void PaintMask(unsigned int locationMask, const LFX_COLOR& color)
{
    for(unsigned i = 0; i < kZones; ++i)
    {
        if(locationMask & (1u << i))
            g_zone[i] = color;
    }
    g_touched |= locationMask;
}

/**
 * LightFX bit i (plane×height×lr) → amBX-style 9×3 index.
 * Front (near user) → South, Rear → North; Upper → Top layer 0.
 * index = layer * 9 + compass_row * 3 + col.
 */
int ZoneToCubeIndex(unsigned zone)
{
    if(zone >= kZones)
        return -1;
    const unsigned plane = zone / 9;   /* 0 front, 1 middle, 2 rear */
    const unsigned within = zone % 9;
    const unsigned height = within / 3; /* 0 lower, 1 middle, 2 upper */
    const unsigned lr = within % 3;     /* 0 left, 1 center, 2 right */
    const int layer = 2 - static_cast<int>(height); /* upper→0 top */
    const int compass_row = (plane == 0) ? 2 : (plane == 1 ? 1 : 0); /* F→S, M→C, R→N */
    return layer * 9 + compass_row * 3 + static_cast<int>(lr);
}

void ZonesToGrid(std::uint32_t* out27)
{
    std::memset(out27, 0, sizeof(std::uint32_t) * static_cast<size_t>(kGridCells));

    /* Real LightFX hardware has a handful of lights, and games that only ever
     * address the FRONT plane (e.g. Race The Sun: mask 0x1FF) mean "all lights
     * on the device". Mapped literally into a room that lights one wall only,
     * so when the middle and rear planes are untouched, mirror front into them. */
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
    std::uint32_t grid[kGridCells]{};
    ZonesToGrid(grid);

    /* Race The Sun calls LFX_Light + LFX_Update 500+ times a second with the same
     * colour. Skip identical frames; keep-alive re-sends so the plugin does not
     * treat the source as idle. */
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
    if(!description || descriptionSize < sizeof("OpenRGB LightFX"))
        return LFX_ERROR_BUFFSIZE;
    std::snprintf(description, descriptionSize, "OpenRGB LightFX");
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
    if(!ValidLight(deviceIndex, lightIndex))
        return g_init ? LFX_ERROR_NOLIGHTS : LFX_ERROR_NOINIT;
    if(!description || descriptionSize < 8)
        return LFX_ERROR_BUFFSIZE;
    std::snprintf(description, descriptionSize, "Zone %u", lightIndex);
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_GetLightLocation(const unsigned int deviceIndex,
                                       const unsigned int lightIndex,
                                       PLFX_POSITION const location)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!ValidLight(deviceIndex, lightIndex) || !location)
        return g_init ? LFX_ERROR_NOLIGHTS : LFX_ERROR_NOINIT;
    *location = IndexToPosition(lightIndex);
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_GetLightColor(const unsigned int deviceIndex,
                                    const unsigned int lightIndex,
                                    PLFX_COLOR const color)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if(!ValidLight(deviceIndex, lightIndex) || !color)
        return g_init ? LFX_ERROR_NOLIGHTS : LFX_ERROR_NOINIT;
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
                                          const unsigned int /*actionType*/,
                                          const PLFX_COLOR color)
{
    return LFX_SetLightColor(deviceIndex, lightIndex, color);
}

LFX_RESULT STDCALL LFX_SetLightActionColorEx(const unsigned int deviceIndex,
                                            const unsigned int lightIndex,
                                            const unsigned int /*actionType*/,
                                            const PLFX_COLOR primary,
                                            const PLFX_COLOR /*secondary*/)
{
    return LFX_SetLightColor(deviceIndex, lightIndex, primary);
}

LFX_RESULT STDCALL LFX_ActionColor(const unsigned int locationMask,
                                  const unsigned int /*actionType*/,
                                  const unsigned int packedColor)
{
    return LFX_Light(locationMask, packedColor);
}

LFX_RESULT STDCALL LFX_ActionColorEx(const unsigned int locationMask,
                                    const unsigned int /*actionType*/,
                                    const unsigned int packedPrimary,
                                    const unsigned int /*packedSecondary*/)
{
    return LFX_Light(locationMask, packedPrimary);
}

LFX_RESULT STDCALL LFX_SetTiming(const int timing)
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_timing = timing;
    return LFX_SUCCESS;
}

LFX_RESULT STDCALL LFX_GetVersion(char* const version, const unsigned int versionSize)
{
    if(!version || versionSize < 8)
        return LFX_ERROR_BUFFSIZE;
    std::snprintf(version, versionSize, "2.2.0.0");
    return LFX_SUCCESS;
}

} // extern "C"

#ifdef _WIN32
BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    /* Loader lock: no sockets, files or locks. Session start/end live in
     * LFX_Initialize / LFX_Release. */
    if(reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(module);
        /* Pin: detached network worker threads run this module's code. */
        HMODULE pinned = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           reinterpret_cast<LPCWSTR>(&DllMain),
                           &pinned);
        /* Default to sampled capture (full flushes every line on the game thread). */
        if(GetEnvironmentVariableA("OPENRGB_GW_CAPTURE", nullptr, 0) == 0)
            SetEnvironmentVariableA("OPENRGB_GW_CAPTURE", "sampled");
    }
    return TRUE;
}
#endif
