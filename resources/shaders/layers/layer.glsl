// SPDX-License-Identifier: GPL-2.0-or-later
/* The colour of an effect layer anywhere in the room, one texel per point. This file goes in front of
   the shader for the layer's kind (volume.frag, minecraft.frag, ...), which supplies layerColor(). One
   big shader for everything took Direct3D minutes to compile.
   Drawn for the room grid: each layer is a pass of its own that blends over the pass before it.
   With LIGHTS defined, drawn for the lights themselves (EffectLayer.cpp): one layer, not blended.
   The block matches Values in EffectLayer.h; what each value means is said in
   GpuRoomGridOverlay.h. No vec3 or mat3 in it: Direct3D cannot lay those out the same way. */
#include "effects/points.glsl"
struct Layer
{
    int first;           /* nothing below this layer yet */
    int projection;      /* ShaderField::ProjectionMode */
    int blend;
    int finish;
    int place;           /* 0 the effect's box, 1 the room inside that box, 2 the whole room */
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
    int pat_color_from;  /* 0 the pattern's own colours, 1 the effect's */
    int pat_rich;
    int pat_count;
    vec4 origin;
    vec4 half_ext;
    vec4 room_min;
    vec4 room_max;
    vec4 shear;
    vec4 after;          /* overlay only, Output and Surfaces: gain, gamma, blocks across the room, SURF_* (+ 64: nothing outside the box) */
    vec4 rot[3];         /* columns */
    vec4 palette[16];    /* the effect's, then the pattern's */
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
    vec4 zones[64];      /* u min, u max, v min, v max */
    vec4 rot[3];         /* columns; use as delta * mat3 (world to plane) */
};
UNIFORMS(0) Grid
{
#ifdef LIGHTS
    ivec4 u_run;
#endif
    Layer u_layer;
    Screen u_screen[4];
    vec4 u_own[40];      /* what only this kind knows: set where the effect fills its layer */
    int u_screen_count;
    int u_wave_count;
    float u_wave_cycles;
    float u_wave_min_sigma; /* overlay only: thinnest ring that still shows on the grid */
    float u_grid_scale_mm;
    float u_grid_brightness; /* 1 for all but the last layer */
    int u_grid_last;         /* overlay only: 1 goes to the screen next, 2 without its unlit dots */
};
TEXTURE(1) sampler2D u_points;
#ifdef LIGHTS
TEXTURE(2) sampler2D u_lights;  /* four numbers about each light: SpatialEffect3D::DescribeLights */
#else
TEXTURE(2) sampler2D u_below;   /* the layers so far */
#endif
TEXTURE(3) sampler2D u_atlas;
/* Colors and patterns (pattern_color.glsl): how strong and which colour. For the lights a list, for the
   room grid the effect's box in slices. */
TEXTURE(4) sampler2D u_pattern;

#ifdef LIGHTS
vec4 g_light;
/* The light being drawn; a grid point is no light, and takes the second. */
#define LIGHT_OR(other) g_light
#else
#define LIGHT_OR(other) (other)
#endif
float g_alpha = 1.0;           /* lights only: what goes with the colour */

/* The layer's colour at a point; p01 = the point's place in the layer's volume, 0..1. */
vec3 layerColor(vec3 world, vec3 p01);

float axis01(float v, float lo, float hi)
{
    float d = hi - lo;
    if(abs(d) < 1e-6) return 0.5;
    return clamp((v - lo) / d, 0.0, 1.0);
}

#include "layers/finish.glsl"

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

/* SpatialEffect3D::EffectVolumeShape; more than 1 is outside. */
float shapeNd(vec3 nrm, int shape)
{
    if(shape == 1) return length(nrm);
    if(shape == 2) return max(length(nrm.xz), abs(nrm.y));
    if(shape == 3)
    {
        float t = clamp(0.5 * (1.0 - nrm.y), 0.0, 1.0);
        return max(length(nrm.xz) / max(t, 1e-4), abs(nrm.y));
    }
    if(shape == 4) return max(max(nrm.x + nrm.y + nrm.z, nrm.x - nrm.y - nrm.z),
                              max(nrm.y - nrm.x - nrm.z, nrm.z - nrm.x - nrm.y));
    return max(max(abs(nrm.x), abs(nrm.y)), abs(nrm.z));
}

/* False: outside the effect. */
bool worldToP01(vec3 world, out vec3 p01)
{
    vec3 nrm = vec3(0.0);
    if(u_layer.place != 2)
    {
        nrm = worldToLayer(world) / max(u_layer.half_ext.xyz, vec3(1e-4));
    }
    p01 = (u_layer.place == 0)
        ? clamp(0.5 + 0.5 * nrm, 0.0, 1.0)
        : vec3(axis01(world.x, u_layer.room_min.x, u_layer.room_max.x),
               axis01(world.y, u_layer.room_min.y, u_layer.room_max.y),
               axis01(world.z, u_layer.room_min.z, u_layer.room_max.z));
    return shapeNd(nrm, u_layer.volume_shape) <= 1.0;
}

/* Reading a box kept as n slices of n x n, one above the other: the two spots to mix, and how much of the second. */
float boxSpots(int n, vec3 p01, out vec2 near, out vec2 far)
{
    float nf = float(max(n, 2));
    vec3 cell = clamp(p01, 0.0, 1.0) * (nf - 1.0);
    float slice = floor(cell.z);
    float next = min(slice + 1.0, nf - 1.0);
    near = vec2((cell.x + 0.5) / nf, (slice * nf + cell.y + 0.5) / (nf * nf));
    far = vec2(near.x, (next * nf + cell.y + 0.5) / (nf * nf));
    return cell.z - slice;
}

/* The pattern's colour, dimmed where the pattern is weak. */
vec3 patternColor(vec3 world)
{
#ifdef LIGHTS
    vec2 found = LIST(u_pattern, runPoint(u_run)).rg;
#else
    vec3 box01 = 0.5 + 0.5 * worldToLayer(world) / max(u_layer.half_ext.xyz, vec3(1e-4));
    vec2 near, far;
    float into = boxSpots(int(textureSize(u_pattern, 0).x), box01, near, far);
    vec2 found = mix(textureLod(u_pattern, near, 0.0).rg, textureLod(u_pattern, far, 0.0).rg, into);
#endif
    vec3 color;
    if(u_layer.pat_color_from == 0) color = paletteColor(8, u_layer.pat_count, found.g);
    else color = finishColor(Finish(found.g, 1.0, 1.0, 0.0, 0.0, u_layer.palette_count > 0 && u_layer.rainbow == 0, true));
    float weakest = u_layer.pat_rich != 0 ? 0.22 : 0.08;
    return color * mix(weakest, 1.0, found.r);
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

#ifdef LIGHTS
void main()
{
    int i = runPoint(u_run);
    frag_color = vec4(0.0);
    if(i >= u_run.y) return;
    vec3 position = LIST(u_points, i).xyz;
    g_light = LIST(u_lights, i);
    vec3 p01;
    if(!worldToP01(position, p01)) return;
    vec3 color = layerColor(position, p01);
    frag_color = vec4(clamp(color, 0.0, 1.0), g_alpha);
}
#else
/* An LED at half its number looks far brighter than a screen at half: lift the dim colours to match.
   The hue stays, black stays black. */
vec3 asLedLooks(vec3 color)
{
    float most = max(color.r, max(color.g, color.b));
    return most > 1e-4 ? color * pow(min(most, 1.0), -0.55) : color;
}

/* Like SpatialEffect3D::PostProcessColorGrid. */
vec3 afterOutput(vec3 color)
{
    color = min(color * u_layer.after.x, vec3(1.0));
    float lum = dot(color, vec3(0.299, 0.587, 0.114));
    return lum > 0.001 && u_layer.after.y != 1.0 ? min(color * pow(lum, u_layer.after.y - 1.0), vec3(1.0)) : color;
}

/* Like SpatialEffect3D::IsPointOnActiveSurface: the nearest side of the room has to be ticked. */
bool onSurface(vec3 world)
{
    int mask = int(u_layer.after.w + 0.5);
    vec3 low = world - u_layer.room_min.xyz;
    vec3 high = u_layer.room_max.xyz - world;
    if(mask >= 64)
    {
        if(any(lessThan(min(low, high), vec3(-1e-3)))) return false;
        mask -= 64;
    }
    if(mask == 63) return true;
    float best = low.y;
    int side = 1;
    if(high.y < best) { best = high.y; side = 2; }
    if(low.x < best) { best = low.x; side = 4; }
    if(high.x < best) { best = high.x; side = 8; }
    if(low.z < best) { best = low.z; side = 16; }
    if(high.z < best) { side = 32; }
    return (mask / side) % 2 == 1;
}

/* Like SpatialEffect3D::SnapToSampling: everything in one block shows the colour of its middle, but no block
   carries a place across the edge of the effect. */
vec3 blockMiddle(vec3 world)
{
    float cells = u_layer.after.z;
    if(cells <= 0.0) return world;
    vec3 size = max(u_layer.room_max.xyz - u_layer.room_min.xyz, vec3(1e-4));
    vec3 at = (world - u_layer.room_min.xyz) / size;
    vec3 middle = u_layer.room_min.xyz + (floor(at * cells) + 0.5) / cells * size;
    vec3 p01;
    return worldToP01(middle, p01) == worldToP01(world, p01) ? middle : world;
}

void main()
{
    ivec2 texel = ivec2(gl_FragCoord.xy);
    vec3 position = texelFetch(u_points, texel, 0).xyz;
    vec3 below = (u_layer.first != 0) ? vec3(0.0) : texelFetch(u_below, texel, 0).rgb;
    vec3 p01;
    bool lit = onSurface(position);
    position = blockMiddle(position);
    vec3 color = lit && worldToP01(position, p01) ? afterOutput(layerColor(position, p01)) : vec3(0.0);
    color = blendRgb(below, color, u_layer.blend);
    if(u_grid_last != 0) color = asLedLooks(color);
    bool unlit = max(color.r, max(color.g, color.b)) < 0.03;
    frag_color = vec4(color * u_grid_brightness, u_grid_last == 2 && unlit ? 0.0 : 1.0);
}
#endif
