// SPDX-License-Identifier: GPL-2.0-or-later
// TEMP-PROFILE (feature/gpu-worker): where the window thread's time goes while a game runs.
// Remove before merging.
#pragma once

namespace TempTiming
{
void TickGap(double ms);     /* time between two effect ticks */
void Render(double ms);      /* RenderEffectStack */
void SwitchIn(double ms);    /* makeCurrent to the GPU pool context (first GPU job of a frame) */
void GpuSpan(double ms);     /* from the switch-in to the end of the frame's switch-out */
void SwitchOut(double ms);   /* doneCurrent + host restore at the end of the frame */
void Paint(double ms);       /* LEDViewport3D::paintGL */
double NowMs();
/* Parts of LEDViewport3D::paintGL (index into the names in TempTimingProbe.cpp). */
void PaintPart(int part, double ms);
struct PartScope
{
    int part;
    double t0;
    explicit PartScope(int p) : part(p), t0(NowMs()) {}
    ~PartScope() { PaintPart(part, NowMs() - t0); }
};
}
