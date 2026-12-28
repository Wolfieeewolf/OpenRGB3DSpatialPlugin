// SPDX-License-Identifier: GPL-2.0-or-later
/* Effect layer: an effect's volume (see layer.glsl). For the room grid its slices are stacked in one
   picture; for the lights the author's shader has just been run at the very same points. */
#include "layers/bands.glsl"
/* u_own, set by FolderVolumeEffect::FillLook: */
#define EDGE_FADE u_own[0].x
#define MUSIC_PICKS (u_own[0].y > 0.5) /* one colour for all of it, see musicColor */
#define MUSIC_COLOR u_own[0].z
#define MUSIC_HUE (u_own[0].w > 0.5)   /* that colour is a hue, whatever the palette */

#ifdef LIGHTS
vec3 volumeSample(vec3 p01)
{
    return texelFetch(u_atlas, ivec2(gl_FragCoord.xy), 0).rgb;
}
#else
vec3 volumeSample(vec3 p01)
{
    vec2 near, far;
    float into = boxSpots(u_layer.atlas_n, p01, near, far);
    return mix(textureLod(u_atlas, near, 0.0).rgb, textureLod(u_atlas, far, 0.0).rgb, into);
}
#endif

/* Darker with the distance from the anchor, against the middle one of the half sizes. */
float depthShade(vec3 p01)
{
    if(u_layer.depth_shade == 0) return 1.0;
    vec3 he = max(u_layer.half_ext.xyz, vec3(1e-4));
    float lo = min(he.x, min(he.y, he.z));
    float hi = max(he.x, max(he.y, he.z));
    float med = max(he.x + he.y + he.z - lo - hi, 0.2 * hi);
    float far = min(1.0, length((p01 - 0.5) * 2.0 * he) / (med * 1.7320508));
    return 1.0 - 0.33 * far;
}

/* Edge fade: darker towards the walls. */
float edgeShade(vec3 world)
{
    if(EDGE_FADE <= 0.0) return 1.0;
    vec2 size = max(u_layer.room_max.xz - u_layer.room_min.xz, vec2(1e-4));
    vec2 out01 = abs((world.xz - u_layer.room_min.xz) / size - 0.5) * 2.0;
    return 1.0 - EDGE_FADE * smoothstep(0.0, 1.0, max(out01.x, out01.y));
}

/* Audio looks: "Music picks". */
void musicColor(inout Finish f)
{
    if(!MUSIC_PICKS) return; /* along the shape, as the look says */
    f.t = MUSIC_COLOR;
    f.gloss = f.value;
    f.scroll = false;
    f.use_palette = f.use_palette && !MUSIC_HUE;
    if(!f.use_palette) f.t -= u_layer.hue_scroll / 360.0; /* stays as it is */
}

/* band: how a height band shifts the colours, and how close together it puts them. */
vec3 volumeColor(vec3 samp, vec2 band)
{
    if(u_layer.finish == 0)
    {
        float most = max(samp.x, max(samp.y, samp.z));
        return applyHueSat(u_layer.material_rich != 0 || most <= 0.0 ? samp : samp / most * flatLight(most));
    }
    Finish f = readFinish(samp);
    if(u_layer.finish == 7) musicColor(f);
    f.t = f.t * band.y + band.x;
    if(f.use_palette && !f.scroll) f.t = thereAndBack(f.t);
    return finishColor(f);
}

vec3 layerColor(vec3 world, vec3 p01)
{
    vec3 samp = volumeSample(p01);
    float shade = depthShade(p01) * edgeShade(world) * u_layer.brightness;
    if(u_layer.pat_on != 0)
    {
        /* Pattern is the colour; the look's own value is the shape. */
        return patternColor(world) * finishValue(samp) * shade;
    }
    if(!bandsOn()) return volumeColor(samp, vec2(0.0, 1.0)) * shade;
    vec2 low, high;
    float into = bandsAt(world, low, high);
    return mix(volumeColor(samp, low), volumeColor(samp, high), into) * shade;
}
