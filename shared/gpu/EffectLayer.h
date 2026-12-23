// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTLAYER_H
#define EFFECTLAYER_H

#include "EffectGpu.h"
#include "GpuRoomGridOverlay.h"

/**
 * Draws an effect's layer (GpuRoomGridOverlayLayer) with the shader for its kind, from
 * resources/shaders/layers. The room grid and the lights use the same shaders, so they always show
 * the same thing: the 3D view draws the layer at its grid points, EffectLayer::Lights at the lights.
 */
namespace EffectLayer
{
/** The shader for a GpuRoomGridOverlayLayer::Kind, below resources/shaders. */
const char* ShaderName(int kind);

/** The uniform block of layer.glsl, std140. */
struct Values
{
    struct Layer
    {
        int   first, projection, blend, finish;
        int   place, volume_tools, volume_shape, atlas_n;
        int   rainbow, depth_shade, material_rich, palette_count;
        float brightness, hue_scroll, hue_shift, sat_mul;
        int   pat_on, pat_mode, pat_color_from, pat_rich;
        float pat_dir, pat_feature, pat_phase, pad;
        float origin[4];
        float half_ext[4];
        float room_min[4];
        float room_max[4];
        float shear[4];
        float rot[3][4];
        float palette[GpuRoomGridOverlayLayer::kMaxPalette][4];
    };
    struct Screen
    {
        int   frame_w, frame_h, row0, zone_count;
        float max_mm, coverage, softness, curve;
        float brightness, threshold, white_rolloff, white_rolloff_max;
        float vibrance;
        int   inverted;
        float half_size[2];
        float pos[4];
        float inv_scale[4];
        float gain[4];
        float crop[4];
        float zones[GpuRoomGridOverlayLayer::kMaxScreenZones][4];
        float rot[3][4];
    };
    Layer  layer;
    Screen screens[GpuRoomGridOverlayLayer::kMaxScreenPlanes];
    float  own[GpuRoomGridOverlayLayer::kOwnSlots][4];
    int    screen_count;
    int    wave_count;
    float  wave_cycles;
    float  wave_min_sigma;
    float  grid_scale_mm;
    float  grid_brightness;
    float  pad[2];
};
Values ValuesOf(const GpuRoomGridOverlayLayer& layer);

/** Colors and patterns: a picture kPatternWidth wide and 2 high, four floats per texel. */
std::vector<float> PatternTexels(const GpuRoomGridOverlayLayer& layer);

/** One set of lights, coloured by an effect's layer. */
class Lights
{
public:
    /** `points`: x, y, z for each light. `about`: four numbers for each, for the shader (g_light), or
     *  empty. A layer with a lights_first normally gives what it drew the frame before: an author's
     *  shader can take long, and the window must not wait for it. Nothing is drawn while a shader
     *  compiles and when the GPU is no use. */
    void Ask(const GpuRoomGridOverlayLayer& layer, const std::vector<float>& points, const std::vector<float>& about);
    /** What was asked for: RGBA8, one per light; the last is what the shader sends along (g_alpha).
     *  Empty when nothing was. */
    QByteArray Take();

private:
    /** Numbers that mostly stay as they were: sent again only when they change. */
    struct List
    {
        std::vector<float>  numbers;
        int                 each = 0;
        EffectGpu::InputRef input;
        const EffectGpu::InputRef& Update(const std::vector<float>& now, int per_entry);
    };

    List              points_;
    List              about_;
    int               asked_ = 0; /* how many lights */
    QByteArray        ready_;     /* nothing to wait for: these */
    EffectGpu::Output output_;
};
}

#endif
