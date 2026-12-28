// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "gpu/EffectGpu.h"

#include <vector>

/** What one effect does everywhere in the room, for a shader to draw (shared/gpu/EffectLayer.h):
 *  at the points of the room grid, and for many effects at the lights too.
 *  Effects hand over plain pixels (atlas_rgba, data_f32, pattern_*); the 3D view uploads them
 *  into its own textures when it next draws. No GPU handles cross between the two.
 *  Atlas texels are what volumeMain gives — finish_mode maps them to display RGB. */
struct GpuRoomGridOverlayLayer
{
    static constexpr int kMaxLayers = 4;
    static constexpr int kMaxPalette = 8;

    /** How to interpret atlas RGB → display RGB (see resources/shaders/layers/volume.frag). */
    enum Finish : int
    {
        FinishRgb = 0,       /* atlas already display RGB */
        FinishSurface = 2,   /* r=intensity, g=plasma → rainbow/palette * intensity */
        FinishScalarRainbow = 3, /* r=value → rainbow(value) * value */
        FinishScalarPalette = 4, /* r=value → palette(value) * value */
        FinishHex = 5,       /* r=value, g=hue01 → rainbow(hue) * value */
        FinishHexAtlas = 6,  /* xy→hue via atan2, z=value */
        FinishAudio = 7,     /* r=intensity, g=gradient → palette/rainbow(g) * a lifted r */
        FinishHexPalette = 8, /* r=value, g=hue01 → palette(hue01) * value (finish_hex, Rainbow off) */
        FinishLight = 9,     /* r=how much light, g=its colour, b=how white hot: fades to black as light does */
    };
    /** finish_depth: darker with the distance from the anchor. */
    bool depth_shade = false;
    /** Rainbow (vs palette) for FinishAudio. */
    bool rainbow = false;
    /** 0 = Flat/Basic colour×intensity; 1 = Rich shade/highlight material. */
    int material_rich = 1;
    float hue_shift_deg = 0.0f;
    float sat_mul = 1.0f;

    /** What the texture holds and how the overlay shader reads it. */
    enum Kind : int
    {
        KindVolumeAtlas = 0, /* n×n×n packed volume atlas (FolderVolume) */
        KindProjected2D = 1, /* 2D RGBA frame (row 0 = top) projected onto the effect box
                                with `projection` — Shader Field */
        KindScreenMirror = 2, /* capture frames of up to kMaxScreenPlanes display planes stacked
                                 top-to-bottom; per-plane mapping + zones + crop +
                                 Reach falloff + grade in GLSL. The room grid shows the live
                                 frame: wave delay and smoothing are for the lights only. */
        KindReactive = 3,     /* wave list in a 4 × N RGBA32F texture (data_f32); per-point
                                 spread distance / look / glow / colour in GLSL. What is the same
                                 everywhere in a wave comes from ComputeWaveFrame. */
        KindMinecraft = 4,    /* vitals bars + damage flash + Room Ambilight cubemap; per-frame
                                 scalars in `own`, cubemap faces stacked in the RGBA8 texture
                                 (width S, height 6S). */
        KindGameWrapper = 5,  /* what a game sends through a wrapper: its pictures stacked in the
                                 texture, the rest in `own` */
        kKinds
    };

    /** What only this kind knows, laid out where the effect fills its layer. */
    static constexpr int kOwnSlots = 40;
    float own[kOwnSlots][4] = {};
    /** From here on: height bands, for the kinds that have them (bands.glsl). */
    static constexpr int kBandSlots = 32;

    /** Lights only (EffectLayer::Lights): used instead of atlas_rgba / data_f32, and not sent to
     *  the GPU again while it is the same object. */
    EffectGpu::InputRef lights_picture;
    /** Lights only: a list for the kind's own use. */
    EffectGpu::InputRef lights_list;
    /** Lights only (volumes and projected pictures): the author's shader, run at the lights before the
     *  layer is, instead of reading it from a picture. */
    std::shared_ptr<EffectGpu::Job> lights_first;

    /** KindReactive: rows = waves, 4 RGBA32F texels per row (see Reactive overlay fill). */
    std::vector<float> data_f32;
    int data_rows = 0;
    /** KindReactive colour: rainbow cycles (Size) and cyclic palette blend. */
    float reactive_cycles = 1.0f;
    static constexpr int kMaxReactiveWaves = 32;

    static constexpr int kMaxScreenPlanes = 4;
    static constexpr int kMaxScreenZones = 64;
    /** KindScreenMirror: one display plane's mapping and grade. */
    struct ScreenPlane
    {
        int frame_w = 0;
        int frame_h = 0;
        int row0 = 0;                 /* first texture row of this plane's frame */
        float pos[3] = {};            /* plane centre (grid units) = Reach origin */
        float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}; /* world→local, row-major, from
                                         TransformDisplayPlaneWorldToLocal */
        float inv_scale[3] = {1, 1, 1};
        float half_w = 1.0f;          /* grid units */
        float half_h = 1.0f;
        int zone_count = 0;           /* enabled zones; 0 = whole screen */
        float zones[kMaxScreenZones][4] = {}; /* u_min, u_max, v_min, v_max */
        float crop[4] = {0, 1, 0, 1}; /* u_lo, u_hi, v_lo, v_hi (black bars) */
        float max_mm = 0.0f;
        float coverage = 1.0f;
        float softness = 0.0f;
        float curve = 1.0f;
        bool inverted = false;
        float brightness = 1.0f;
        float threshold = 0.0f;
        float white_rolloff = 0.0f;
        float white_rolloff_max = 1.0f;
        float vibrance = 1.0f;
        float gain[3] = {1, 1, 1};
    };
    std::vector<ScreenPlane> screen_planes;
    float grid_scale_mm = 10.0f;
    int kind = KindVolumeAtlas;
    /** KindProjected2D only: frame size and ShaderField::ProjectionMode. */
    int tex_w = 0;
    int tex_h = 0;
    int projection = 0;

    /** RGBA8 pixels: volume atlas (width n, height n*n) or 2D frame (tex_w x tex_h). */
    std::vector<unsigned char> atlas_rgba;
    int atlas_n = 0;
    int blend_mode = 0; /* BlendMode as int */
    float brightness = 1.0f;
    int finish_mode = FinishRgb;
    float hue_scroll_deg = 0.0f;
    int palette_count = 0;
    float palette[kMaxPalette][3] = {};

    /** Colors and patterns: the pattern's kernel gives the colour, the effect's own value stays the shape. */
    bool pattern_on = false;
    int pattern_color_from = 0;      /* 0 the pattern's own colours, 1 the effect's */
    int pattern_material_rich = 1;
    int pattern_palette_count = 0;
    float pattern_palette[kMaxPalette][3] = {};
    /** Room grid: the pattern in the effect's box, laid out like a volume atlas (red: how strong, green: colour). */
    std::vector<unsigned char> pattern_rgba;
    int pattern_n = 0;
    /** Lights only: the same shader, to be run right at the lights. */
    std::shared_ptr<EffectGpu::Job> pattern_first;

    /** Where in the look a point of the room is, and what is outside it. */
    enum Place : int
    {
        PlaceBox = 0,       /* its place in the effect's box, which may be turned and scaled */
        PlaceRoomInBox = 1, /* its place in the room, but dark outside the effect's box */
        PlaceRoom = 2       /* its place in the room, everywhere */
    };
    int place = PlaceBox;
    float origin[3] = {0.0f, 0.0f, 0.0f};
    /** Row-major R; the shader reads it as columns: R^T * delta (VolumeWorldDeltaToLocal). */
    float rot_inv[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float half_ext[3] = {1.0f, 1.0f, 1.0f};
    float room_min[3] = {0.0f, 0.0f, 0.0f};
    float room_max[3] = {1.0f, 1.0f, 1.0f};
    float shear_xy = 0.0f;
    float shear_xz = 0.0f;
    float shear_yz = 0.0f;
    /** Room grid only: what Output and Surfaces do to the lights (SpatialEffect3D::FillOverlayOutput). */
    float output_gain = 1.0f;
    float output_gamma = 1.0f;
    float output_cells = 0.0f; /* 0: no blocks */
    int surfaces = 63;         /* SURF_* */
    bool inside_box = false;   /* nothing outside room_min .. room_max */
    int volume_shape = 0; /* VOLUME_SHAPE_* */
    bool volume_tools = false;
};
