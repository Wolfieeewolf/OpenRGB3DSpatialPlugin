// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "Action.h"
#include "gpu/EffectGpu.h"

namespace Action
{
namespace script
{

struct LedView
{
    const Clip* clip = nullptr;
    int local_ms = 0;
    float progress = 0.0f;
    float axis = 0.0f;
    int seed = 0;
    float intensity = 1.0f;
    RGBColor color = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float min_x = 0.0f;
    float max_x = 1.0f;
    float min_y = 0.0f;
    float max_y = 1.0f;
    float min_z = 0.0f;
    float max_z = 1.0f;
    float nx = 0.5f;
    float ny = 0.5f;
    float nz = 0.5f;
    float radius = 0.0f;
    float height = 0.5f;
    float span_x = 0.0f;
    float span_y = 0.0f;
    float span_z = 0.0f;
    float dx = 0.0f;
    float dy = 0.0f;
    float dz = 0.0f;
};

/** Per-LED script inputs for a GPU batch: axis, seed, x, y, z, nx, ny, nz, radius,
    height, span_x, span_y, span_z, dx, dy, dz (defaults match LedView), then
    sample_axis() and three spare slots. */
struct GpuLedInput
{
    float v[20] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 0.5f, 0.5f,
                   0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                   0.0f, 0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(GpuLedInput) == sizeof(float) * 20, "GpuLedInput is uploaded as a float array");

/** The toolbox folder with the `.fx` files; read once. */
void SetDirectory(const filesystem::path& dir);
/** Read the folder again, after files in it changed. */
void ReloadDirectory();
/** There is a script with that name. */
bool Has(const std::string& id);
/** The effect a clip plays: the name of its script. */
std::string FileId(const Clip& clip);
/** `space: world`: it needs to know where in the room an LED is, not only how far along. */
bool UsesWorld(const std::string& id);
/** Non-empty when `.fx` declares `shader:` (GPU volume sample). */
std::string FieldShader(const std::string& id);
bool UsesField(const std::string& id);
/** Particle mode string (`burst` / `rain` / `fireflies` / `meteors` / `embers` / `swarm`); empty if unused. */
std::string ParticlesMode(const std::string& id);
/** Ribbon mode string (`arc` / `helix` / `sweep` / `cables`); empty if unused. */
std::string RibbonsMode(const std::string& id);
/** `color: ends`: it runs from the clip's first colour to its last. */
bool ColorEnds(const std::string& id);
/** `axis: angle`: its axis goes round the middle. */
bool AxisAngle(const std::string& id);
/** Work out one LED. False when the script says `off`, or there is none. `led` needs its clip. */
bool Run(const std::string& id, LedView* led);

/** True when this effect's script was translated to GLSL and the GPU is up. */
bool GpuCapable(const std::string& id);

/** Ask for the script at every LED: RGBA8, final (intensity and curves are in, like Evaluate*), with
    alpha 0 where the script says `off`. False when the GPU can't: use the interpreter. */
bool AskBatch(const std::string& id,
              const Clip& clip,
              int local_ms,
              const std::vector<GpuLedInput>& leds,
              EffectGpu::Output& output);

} // namespace script

/** Run an LED's script on the CPU, with the clip's curves on top. False when it stays dark. */
bool EvaluateScript(script::LedView* led, RGBColor* out_color, float* out_intensity);

/** GPU batch inputs for one LED, filled exactly like EvaluateClipAtWorld fills LedView. */
void BuildScriptInputAtWorld(const Clip& clip,
                             float x, float y, float z,
                             float min_x, float max_x,
                             float min_y, float max_y,
                             float min_z, float max_z,
                             int seed,
                             script::GpuLedInput* out);

/** GPU batch inputs for one LED on the axis path (as EvaluateClipAtAxis). */
void BuildScriptInputAtAxis(const Clip& clip, float axis_pos, int seed, script::GpuLedInput* out);

} // namespace Action
