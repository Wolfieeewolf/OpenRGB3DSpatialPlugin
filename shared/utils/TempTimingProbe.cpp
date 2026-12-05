// SPDX-License-Identifier: GPL-2.0-or-later
// TEMP-PROFILE (feature/gpu-worker). Remove before merging.
#include "TempTimingProbe.h"
#include "PluginLog.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <mutex>

namespace
{
struct Stat
{
    int n = 0;
    double sum = 0.0;
    double max = 0.0;
    void Add(double v)
    {
        n++;
        sum += v;
        max = std::max(max, v);
    }
    double Avg() const { return n ? sum / n : 0.0; }
};

std::mutex g_mu;
Stat g_gap, g_render, g_in, g_span, g_out, g_paint;
double g_window_start = 0.0;
const char* const kPartNames[] = {"start",  "room",     "planes",  "props",   "gridovl", "controllers",
                                  "blockers+figure+refs", "volume", "gizmo",   "text2d",  "seal",
                                  "  ovl-upload", "  ovl-draw", "  rl-build", "  rl-upload", "  rl-draw+rest"};
constexpr int kParts = (int)(sizeof(kPartNames) / sizeof(kPartNames[0]));
Stat g_parts[kParts];

void MaybeLogLocked()
{
    const double now = TempTiming::NowMs();
    if(g_window_start == 0.0)
    {
        g_window_start = now;
        return;
    }
    const double win = now - g_window_start;
    if(win < 2000.0)
    {
        return;
    }
    const double busy = g_render.sum + g_paint.sum;
    LOG_INFO("[3DSpatial][TIMING] %.0f ms: ticks %d (%.1f/s) gap avg %.1f max %.1f | render avg %.1f max %.1f "
             "(gpu span avg %.1f max %.1f, switch in %.2f/%.2f, out %.2f/%.2f, frames with gpu %d) | "
             "paint %d (%.1f/s) avg %.1f max %.1f | render+paint %.0f ms, rest %.0f ms",
             win, g_gap.n, g_gap.n * 1000.0 / win, g_gap.Avg(), g_gap.max, g_render.Avg(), g_render.max,
             g_span.Avg(), g_span.max, g_in.Avg(), g_in.max, g_out.Avg(), g_out.max, g_span.n,
             g_paint.n, g_paint.n * 1000.0 / win, g_paint.Avg(), g_paint.max, busy, win - busy);
    if(g_paint.n > 0)
    {
        char line[1024];
        int len = 0;
        for(int i = 0; i < kParts && len < (int)sizeof(line) - 64; i++)
        {
            len += std::snprintf(line + len, sizeof(line) - (size_t)len, "%s %.1f/%.1f  ", kPartNames[i],
                                 g_parts[i].Avg(), g_parts[i].max);
        }
        LOG_INFO("[3DSpatial][TIMING] paint parts avg/max ms: %s", line);
    }
    for(Stat& p : g_parts)
    {
        p = Stat{};
    }
    g_gap = g_render = g_in = g_span = g_out = g_paint = Stat{};
    g_window_start = now;
}

void Add(Stat& s, double ms)
{
    std::lock_guard<std::mutex> lock(g_mu);
    s.Add(ms);
    MaybeLogLocked();
}
}

namespace TempTiming
{
double NowMs()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void TickGap(double ms) { Add(g_gap, ms); }
void Render(double ms) { Add(g_render, ms); }
void SwitchIn(double ms) { Add(g_in, ms); }
void GpuSpan(double ms) { Add(g_span, ms); }
void SwitchOut(double ms) { Add(g_out, ms); }
void Paint(double ms) { Add(g_paint, ms); }
void PaintPart(int part, double ms)
{
    if(part < 0 || part >= kParts)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(g_mu);
    g_parts[part].Add(ms);
}
}
