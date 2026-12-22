// SPDX-License-Identifier: GPL-2.0-or-later

#include "ambx_cube.h"
#include "ambx_waveform.h"

#include "../../common/gw_capture_log.h"
#include "../../common/gw_udp_emit.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <share.h>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace AmbxCube
{
/** Wire source: "amBX:<game exe>" (fits the 24-byte GW01 field) so the plugin can
 *  show which game is driving amBX. Prefix "amBX" keeps IsAmbxSource matching. */
static const char* WireSource()
{
    static char s_src[24] = {};
    if(!s_src[0])
    {
        char path[MAX_PATH]{};
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        const char* base = std::strrchr(path, '\\');
        base = base ? base + 1 : path;
        std::snprintf(s_src, sizeof(s_src), "amBX:%s", base);
    }
    return s_src;
}


float Clamp01(float v)
{
    if(v < 0.f)
        return 0.f;
    if(v > 1.f)
        return 1.f;
    return v;
}

std::uint32_t ToColorRef(float r, float g, float b)
{
    const auto R = (std::uint32_t)(Clamp01(r) * 255.f + 0.5f);
    const auto G = (std::uint32_t)(Clamp01(g) * 255.f + 0.5f);
    const auto B = (std::uint32_t)(Clamp01(b) * 255.f + 0.5f);
    return R | (G << 8) | (B << 16);
}

void LocationToCompassCells(std::uint32_t loc, int* cells, int* count)
{
    *count = 0;
    auto add = [&](int row, int col) {
        if(*count >= 9)
            return;
        cells[(*count)++] = row * kCompassCols + col;
    };

    if(loc == kLocEverywhere)
    {
        for(int i = 0; i < 9; ++i)
            cells[(*count)++] = i;
        return;
    }

    if(loc & kLocNorthWest)
        add(0, 0);
    if(loc & kLocNorth)
        add(0, 1);
    if(loc & kLocNorthEast)
        add(0, 2);
    if(loc & kLocWest)
        add(1, 0);
    if(loc & kLocCenter)
        add(1, 1);
    if(loc & kLocEast)
        add(1, 2);
    if(loc & kLocSouthWest)
        add(2, 0);
    if(loc & kLocSouth)
        add(2, 1);
    if(loc & kLocSouthEast)
        add(2, 2);
}

void HeightToLayers(std::uint32_t height, int* layers, int* count)
{
    *count = 0;
    const bool top = (height & kHeightTop) != 0;
    const bool mid = (height & kHeightMiddle) != 0;
    const bool bot = (height & kHeightBottom) != 0;
    if(height == kHeightAny || height == kHeightEvery || (!top && !mid && !bot))
    {
        layers[(*count)++] = 0;
        layers[(*count)++] = 1;
        layers[(*count)++] = 2;
        return;
    }
    if(top)
        layers[(*count)++] = 0;
    if(mid)
        layers[(*count)++] = 1;
    if(bot)
        layers[(*count)++] = 2;
}

void LocHeightToCubeCells(std::uint32_t loc, std::uint32_t height, int* cells, int* count)
{
    *count = 0;
    int compass[9];
    int n_compass = 0;
    LocationToCompassCells(loc, compass, &n_compass);
    int layers[3];
    int n_layers = 0;
    HeightToLayers(height, layers, &n_layers);
    for(int li = 0; li < n_layers; ++li)
    {
        const int base = layers[li] * (kCompassRows * kCompassCols);
        for(int ci = 0; ci < n_compass; ++ci)
        {
            if(*count >= kGridCells)
                return;
            cells[(*count)++] = base + compass[ci];
        }
    }
}

void FrameToGrid(const AmbxPlayer::Frame& frame, std::uint32_t* grid27, std::uint32_t /*height_mask*/)
{
    /* Frames already carry every height (player layer = grid layer: top, middle,
     * bottom); markup without heights was spread by SetDefaultLayers. */
    static_assert(AmbxPlayer::kLightCells == kGridCells, "grid and frame heights differ");
    for(int i = 0; i < kGridCells; ++i)
        grid27[i] = frame.light_set[i] ? ToColorRef(frame.light[i].r, frame.light[i].g, frame.light[i].b) : 0u;
}

/** Player layer bits for markup that names no height (OPENRGB_AMBX_MARKUP_HEIGHT). */
static std::uint8_t LayerBitsFromHeight(std::uint32_t height_mask)
{
    int layers[3];
    int n = 0;
    HeightToLayers(height_mask, layers, &n);
    std::uint8_t bits = 0;
    for(int i = 0; i < n; ++i)
        bits |= (std::uint8_t)(1u << layers[i]);
    return bits ? bits : AmbxPlayer::kAllLayers;
}

void EmitGrid(const std::uint32_t* grid27, bool flush)
{
    GwUdp::SetDeviceGridColorRef(GwUdp::DeviceId::Keyboard, grid27, kGridRows, kGridCols, WireSource());
    GW_CAPTURE(LogGrid("amBX", 0, grid27, kGridRows, kGridCols));
    if(flush)
        GwUdp::FlushDevices(WireSource());
}

void EmitFrameAux(const AmbxPlayer::Frame& frame)
{
    float fan[AmbxPlayer::kCompassCells]{};
    float rumble[AmbxPlayer::kCompassCells]{};
    float speed[AmbxPlayer::kCompassCells]{};
    std::uint8_t waves[AmbxPlayer::kCompassCells]{};
    bool any = false;
    const char* wave_name = "";
    for(int i = 0; i < AmbxPlayer::kCompassCells; ++i)
    {
        if(frame.fan_set[i])
        {
            fan[i] = Clamp01(frame.fan[i]);
            any = true;
        }
        if(frame.rumble_set[i])
        {
            rumble[i] = Clamp01(frame.rumble[i].intensity);
            speed[i] = Clamp01(frame.rumble[i].speed > 0.f ? frame.rumble[i].speed : 0.f);
            if(speed[i] > 1.f)
                speed[i] = 1.f;
            waves[i] = (std::uint8_t)AmbxWave::FromName(frame.rumble[i].waveform.c_str());
            if(waves[i] != AmbxWave::None && (!wave_name || !wave_name[0]))
                wave_name = AmbxWave::ToName((AmbxWave::Id)waves[i]);
            any = true;
        }
    }
    /* Send the all-zero frame once after fan/rumble ends, or the plugin keeps the
     * last level (a stop clears rumble_set, so nothing would be sent). */
    static bool s_sent_any = false;
    if(!any && !s_sent_any)
        return;
    s_sent_any = any;
    GwUdp::EmitAmbxAux(fan, rumble, speed, WireSource(), waves);
#ifdef GW_DEV_LOG
    /* All 9 cells (NW N NE / W C E / SW S SE) for fan, rumble and rumble speed. */
    char detail[480];
    int k = std::snprintf(detail, sizeof(detail), "fan=[");
    for(int i = 0; i < 9 && k < (int)sizeof(detail); ++i)
        k += std::snprintf(detail + k, sizeof(detail) - k, "%s%.2f", i ? (i % 3 ? " " : "/") : "", fan[i]);
    k += std::snprintf(detail + k, sizeof(detail) - k, "] rum=[");
    for(int i = 0; i < 9 && k < (int)sizeof(detail); ++i)
        k += std::snprintf(detail + k, sizeof(detail) - k, "%s%.2f", i ? (i % 3 ? " " : "/") : "", rumble[i]);
    k += std::snprintf(detail + k, sizeof(detail) - k, "] spd=[");
    for(int i = 0; i < 9 && k < (int)sizeof(detail); ++i)
        k += std::snprintf(detail + k, sizeof(detail) - k, "%s%.2f", i ? (i % 3 ? " " : "/") : "", speed[i]);
    if(k < (int)sizeof(detail))
        std::snprintf(detail + k, sizeof(detail) - k, "] wave=%s", wave_name && wave_name[0] ? wave_name : "-");
    GW_CAPTURE(LogApi("amBX.aux", detail));
#endif
}

static std::uint32_t MarkupHeightMask()
{
#ifdef _WIN32
    char buf[32]{};
    const DWORD n = GW_DEV_ENV("OPENRGB_AMBX_MARKUP_HEIGHT", buf, sizeof(buf));
    if(n > 0 && n < sizeof(buf))
    {
        for(DWORD i = 0; i < n; ++i)
        {
            if(buf[i] >= 'A' && buf[i] <= 'Z')
                buf[i] = (char)(buf[i] - 'A' + 'a');
        }
        if(std::strcmp(buf, "middle") == 0 || std::strcmp(buf, "mid") == 0)
            return kHeightMiddle;
        if(std::strcmp(buf, "top") == 0)
            return kHeightTop;
        if(std::strcmp(buf, "bottom") == 0 || std::strcmp(buf, "bot") == 0)
            return kHeightBottom;
    }
#endif
    /* Zinc markup has no height — Philips “any” = every layer. */
    return kHeightEvery;
}

#ifdef GW_DEV_LOG
/* OPENRGB_AMBX_TRACE=<file>: one line per changed output frame, for comparing
 * our player with Philips' engine (tools ambx_replay + ambx_compare.py):
 *   <UTC FILETIME> L <27 x r,g,b 0..1, "-" unset> F <9 fans> R <9 waveform:intensity> */
static void TraceFrame(const AmbxPlayer::Frame& frame)
{
    static FILE* s_f = [] {
        char path[MAX_PATH]{};
        const DWORD n = GetEnvironmentVariableA("OPENRGB_AMBX_TRACE", path, MAX_PATH);
        if(n == 0 || n >= MAX_PATH)
            return (FILE*)nullptr;
        return _fsopen(path, "w", _SH_DENYWR);
    }();
    if(!s_f)
        return;
    static std::string s_last;
    std::string line;
    line.reserve(1024);
    char tmp[64];
    line += "L";
    for(int i = 0; i < AmbxPlayer::kLightCells; ++i)
    {
        if(!frame.light_set[i])
            line += " -";
        else
        {
            std::snprintf(tmp, sizeof(tmp), " %.3f,%.3f,%.3f", frame.light[i].r, frame.light[i].g, frame.light[i].b);
            line += tmp;
        }
    }
    line += " F";
    for(int i = 0; i < AmbxPlayer::kCompassCells; ++i)
    {
        if(!frame.fan_set[i])
            line += " -";
        else
        {
            std::snprintf(tmp, sizeof(tmp), " %.3f", frame.fan[i]);
            line += tmp;
        }
    }
    line += " R";
    for(int i = 0; i < AmbxPlayer::kCompassCells; ++i)
    {
        if(!frame.rumble_set[i])
            line += " -";
        else
        {
            std::snprintf(tmp, sizeof(tmp), " %s:%.3f:%.3f",
                          frame.rumble[i].waveform.empty() ? "?" : frame.rumble[i].waveform.c_str(),
                          frame.rumble[i].intensity, frame.rumble[i].speed);
            line += tmp;
        }
    }
    if(line == s_last)
        return;
    s_last = line;
    FILETIME ft{};
    GetSystemTimePreciseAsFileTime(&ft);
    const unsigned long long t = ((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    std::fprintf(s_f, "%llu %s\n", t, line.c_str());
    std::fflush(s_f);
}
#endif

void (*g_grid_under)(std::uint32_t* grid27, const AmbxPlayer::Frame& frame) = nullptr;

void EmitPlayerFrame(const AmbxPlayer::Frame& frame)
{
#ifdef GW_DEV_LOG
    TraceFrame(frame);
    /* OPENRGB_AMBX_TRACE_ONLY=1: trace, send nothing (ambx_replay --follow runs
     * beside Philips' engine, which drives the devices). */
    static const bool s_trace_only = [] {
        char v[8]{};
        return GetEnvironmentVariableA("OPENRGB_AMBX_TRACE_ONLY", v, sizeof(v)) && v[0] == '1';
    }();
    if(s_trace_only)
        return;
#endif
    std::uint32_t grid[kGridCells];
#ifndef AMBX_CUBE_NO_PLAYER /* the capture-only hook DLLs build without the player */
    static const bool s_layers_set = [] {
        AmbxPlayer::SetDefaultLayers(LayerBitsFromHeight(MarkupHeightMask()));
        return true;
    }();
    (void)s_layers_set;
#endif
    FrameToGrid(frame, grid, kHeightEvery);
    if(g_grid_under)
        g_grid_under(grid, frame); /* game-frame base light under unlit cells */
    /* Stage grid without flush — EmitFrameAux / FlushDevices packs grid+aux in
     * one SDK blob (async worker keeps only the latest pending push). */
    EmitGrid(grid, false);
    EmitFrameAux(frame);
    GwUdp::FlushDevices(WireSource());
}

} // namespace AmbxCube
