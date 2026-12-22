// SPDX-License-Identifier: GPL-2.0-or-later
/* Room grid, effect field: the colour of every grid point, one texel per point. Each effect layer is
   a pass of its own that blends over the pass before it. This file goes in front of the shader for
   the layer's kind (grid_volume.frag, grid_frame.frag, ...), which supplies layerColor(). One big
   shader for everything took Direct3D minutes to compile.
   The block matches EffectGridBlock in LEDViewport3D_RoomGrid.cpp; what each value means is said in
   GpuRoomGridOverlay.h. No vec3 or mat3 in it: Direct3D cannot lay those out the same way. */
struct Layer
{
    int first;           /* nothing below this layer yet */
    int projection;      /* ShaderField::ProjectionMode */
    int blend;
    int finish;
    int sample_room;
    int volume_tools;
    int volume_shape;
    int atlas_n;
    int rainbow;
    int depth_shade;
    int material_rich;
    int palette_count;
    float brightness;
    float hue_scroll;
    float hue_shift;
    float sat_mul;
    int pat_on;
    int pat_mode;        /* StripPatternSurface::UnfoldMode */
    int pat_color_from;  /* 0 kernel palette, 1 effect colours */
    int pat_rich;
    float pat_dir;       /* degrees */
    float pat_feature;   /* Size: zoom of the strip axes */
    float pat_phase;
    vec4 origin;
    vec4 half_ext;
    vec4 room_min;
    vec4 room_max;
    vec4 shear;
    vec4 rot[3];         /* columns */
    vec4 palette[8];
};
/* One display plane of a Screen Mirror layer. */
struct Screen
{
    int frame_w;
    int frame_h;
    int row0;            /* first row of this plane's frame in the stacked texture */
    int zone_count;
    float max_mm;
    float coverage;
    float softness;
    float curve;
    float brightness;
    float threshold;
    float white_rolloff;
    float white_rolloff_max;
    float vibrance;
    int inverted;
    vec2 half_size;
    vec4 pos;
    vec4 inv_scale;
    vec4 gain;
    vec4 crop;           /* u lo, u hi, v lo, v hi */
    vec4 zones[4];       /* u min, u max, v min, v max */
    vec4 rot[3];         /* columns; use as delta * mat3 (world to plane) */
};
UNIFORMS(0) Grid
{
    Layer u_layer;
    Screen u_screen[4];
    vec4 u_mc[19];       /* MinecraftGame::FillOverlayLayer */
    int u_screen_count;
    int u_wave_count;
    float u_wave_cycles;
    float u_wave_min_sigma; /* overlay only: thinnest ring that still shows on the grid */
    float u_grid_scale_mm;
    float u_grid_brightness; /* 1 for all but the last layer */
};
TEXTURE(1) sampler2D u_points;
TEXTURE(2) sampler2D u_below;  /* the layers so far */
TEXTURE(3) sampler2D u_atlas;
/* Colors and patterns (SpatialEffect3D::ResolvePatternColor), N x 2: row 0 = strip value,
   row 1 = palette. */
TEXTURE(4) sampler2D u_pattern;
layout(location = 0) out vec4 frag_color;

/* The layer's colour at a grid point; p01 = the point's place in the layer's volume, 0..1. */
vec3 layerColor(vec3 world, vec3 p01);

float axis01(float v, float lo, float hi)
{
    float d = hi - lo;
    if(abs(d) < 1e-6) return 0.5;
    return clamp((v - lo) / d, 0.0, 1.0);
}

vec3 rainbowHue(float hue_deg)
{
    float hue = mod(hue_deg, 360.0);
    if(hue < 0.0) hue += 360.0;
    float c = 1.0;
    float x = c * (1.0 - abs(mod(hue / 60.0, 2.0) - 1.0));
    if(hue < 60.0) return vec3(c, x, 0.0);
    if(hue < 120.0) return vec3(x, c, 0.0);
    if(hue < 180.0) return vec3(0.0, c, x);
    if(hue < 240.0) return vec3(0.0, x, c);
    if(hue < 300.0) return vec3(x, 0.0, c);
    return vec3(c, 0.0, x);
}

vec3 samplePalette(float t)
{
    int n = clamp(u_layer.palette_count, 1, 8);
    float pos = clamp(t, 0.0, 1.0) * float(n - 1);
    int i0 = int(floor(pos));
    int i1 = min(i0 + 1, n - 1);
    float f = pos - float(i0);
    return mix(u_layer.palette[i0].rgb, u_layer.palette[i1].rgb, f);
}

vec3 worldToLayer(vec3 world)
{
    vec3 local = mat3(u_layer.rot[0].xyz, u_layer.rot[1].xyz, u_layer.rot[2].xyz) * (world - u_layer.origin.xyz);
    if(u_layer.volume_tools != 0)
    {
        local.y -= u_layer.shear.z * local.z;
        local.x -= u_layer.shear.x * local.y + u_layer.shear.y * local.z;
    }
    return local;
}

float shapeNd(vec3 nrm, int shape)
{
    if(shape == 1) return length(nrm);
    if(shape == 2) return max(length(nrm.xz), abs(nrm.y));
    if(shape == 3)
    {
        float t = clamp(0.5 * (1.0 - nrm.y), 0.0, 1.0);
        return max(length(nrm.xz) / max(t, 1e-4), abs(nrm.y));
    }
    return max(max(abs(nrm.x), abs(nrm.y)), abs(nrm.z));
}

bool worldToP01(vec3 world, out vec3 p01)
{
    if(u_layer.sample_room != 0)
    {
        p01 = vec3(
            axis01(world.x, u_layer.room_min.x, u_layer.room_max.x),
            axis01(world.y, u_layer.room_min.y, u_layer.room_max.y),
            axis01(world.z, u_layer.room_min.z, u_layer.room_max.z));
        return true;
    }
    vec3 he = max(u_layer.half_ext.xyz, vec3(1e-4));
    vec3 nrm = worldToLayer(world) / he;
    if(shapeNd(nrm, u_layer.volume_shape) > 1.0)
    {
        return false;
    }
    p01 = clamp(0.5 + 0.5 * nrm, 0.0, 1.0);
    return true;
}

/* Mirror of StripPatternSurface::StripCoord01 - keep in sync. */
float stripCoord01(vec3 l, int mode, float dir_deg)
{
    float s = 0.5;
    if(mode == 0) s = 0.5 + 0.5 * tanh(l.x);
    else if(mode == 1) s = 0.5 + 0.5 * tanh(l.y);
    else if(mode == 2) s = 0.5 + 0.5 * tanh(l.z);
    else if(mode == 3 || mode == 8)
    {
        float r = radians(dir_deg);
        s = 0.5 + 0.35 * (cos(r) * l.x + sin(r) * l.z);
    }
    else if(mode == 4)
    {
        return fract(atan(l.z, l.x) / 6.2831853 + 1.0);
    }
    else if(mode == 5) s = 0.5 + 0.5 * tanh((l.x + l.y + l.z) / 3.0);
    else if(mode == 6) s = (abs(l.x) + abs(l.y) + abs(l.z)) / 3.0;
    return clamp(s, 0.0, 1.0);
}

/* Pattern colour: strip k -> palette (Color from Pattern), or s01 -> effect ramp + k shade (Effect). */
vec3 patternColor(vec3 world)
{
    vec3 l = worldToLayer(world) / (max(u_layer.half_ext.xyz, vec3(1e-4)) * max(u_layer.pat_feature, 0.05));
    int mode = u_layer.pat_mode;
    float s01 = (mode == 7) ? u_layer.pat_phase : stripCoord01(l, mode, u_layer.pat_dir);

    int nw = max(textureSize(u_pattern, 0).x, 1);
    float fx = clamp(s01, 0.0, 1.0) * float(nw - 1);
    int x0 = int(floor(fx));
    int x1 = min(x0 + 1, nw - 1);
    float t = fx - float(x0);
    float u = t * t * (3.0 - 2.0 * t);
    float k01 = clamp(mix(texelFetch(u_pattern, ivec2(x0, 0), 0).r, texelFetch(u_pattern, ivec2(x1, 0), 0).r, u), 0.0, 1.0);

    float lut_t = (u_layer.pat_color_from != 0) ? clamp(s01, 0.0, 1.0) : k01;
    float px = fract(lut_t) * float(nw);
    int p0 = int(floor(px)) % nw;
    int p1 = (p0 + 1) % nw;
    vec3 col = mix(texelFetch(u_pattern, ivec2(p0, 1), 0).rgb, texelFetch(u_pattern, ivec2(p1, 1), 0).rgb, px - floor(px));

    if(u_layer.pat_color_from != 0)
    {
        float shade = k01;
        if(u_layer.pat_rich == 0)
        {
            col *= mix(0.12, 1.0, shade);
        }
        else
        {
            float lum = mix(0.38, 1.0, pow(shade, 0.72));
            float tip = mix(1.0, 1.28, shade * 0.35);
            col = clamp(col * lum * tip, 0.0, 1.0);
        }
    }
    return col;
}

vec3 blendRgb(vec3 base, vec3 over, int mode)
{
    if(mode == 2) return min(base + over, vec3(1.0));
    if(mode == 3) return base * over;
    if(mode == 4) return vec3(1.0) - (vec3(1.0) - base) * (vec3(1.0) - over);
    if(mode == 5) return max(base, over);
    if(mode == 6) return min(base, over);
    return over;
}

void main()
{
    ivec2 texel = ivec2(gl_FragCoord.xy);
    vec3 position = texelFetch(u_points, texel, 0).xyz;
    vec3 below = (u_layer.first != 0) ? vec3(0.0) : texelFetch(u_below, texel, 0).rgb;
    vec3 p01;
    vec3 color = worldToP01(position, p01) ? layerColor(position, p01) : vec3(0.0);
    frag_color = vec4(blendRgb(below, color, u_layer.blend) * u_grid_brightness, 1.0);
}
