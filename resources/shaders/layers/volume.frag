// SPDX-License-Identifier: GPL-2.0-or-later
/* Effect layer: an effect's volume (see layer.glsl). For the room grid its slices are stacked in one
   picture; for the lights the author's shader has just been run at the very same points. */
#include "layers/bands.glsl"
/* u_own, set by FolderVolumeEffect::FillLook: */
#define EDGE_FADE u_own[0].x
#define PULSE_FROM int(u_own[0].y)  /* what picks the colour, see pulseColor */
#define PULSE_BOOST u_own[0].z
#define PULSE_RAINBOW u_own[0].w    /* those colours are hues, whatever the palette */
#define PULSE_SLOT(i) u_own[1 + (i) / 4][(i) % 4] /* 12 colours */

#ifdef LIGHTS
vec3 volumeSample(vec3 p01)
{
    return texelFetch(u_atlas, ivec2(gl_FragCoord.xy), 0).rgb;
}
#else
vec3 volumeSample(vec3 p01)
{
    int n = u_layer.atlas_n;
    float nf = float(max(n, 2));
    float fx = clamp(p01.x, 0.0, 1.0) * (nf - 1.0);
    float fy = clamp(p01.y, 0.0, 1.0) * (nf - 1.0);
    float fz = clamp(p01.z, 0.0, 1.0) * (nf - 1.0);
    int z0 = int(floor(fz));
    int z1 = min(z0 + 1, n - 1);
    float tz = fz - float(z0);
    float u = (fx + 0.5) / nf;
    float v0 = (float(z0) * nf + fy + 0.5) / (nf * nf);
    float v1 = (float(z1) * nf + fy + 0.5) / (nf * nf);
    vec3 c0 = textureLod(u_atlas, vec2(u, v0), 0.0).rgb;
    vec3 c1 = textureLod(u_atlas, vec2(u, v1), 0.0).rgb;
    return mix(c0, c1, tz);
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

/* Audio looks: "Pulse color". */
void pulseColor(inout Finish f, vec3 samp)
{
    int from = PULSE_FROM;
    if(from == 0) return;                          /* along the shape, as the look says */
    f.gloss = f.value;                             /* samp.z is not a gloss in these looks */
    if(from == 5) return;                          /* the same, */
    if(from == 1) { f.t = samp.z; return; }        /* but the sparkles keep it there */
    if(from == 6) f.t = samp.y;                    /* the hue of the note */
    else if(from == 4) f.t = PULSE_SLOT(clamp(int(samp.y * 12.0), 0, 11)); /* each note its own */
    else if(from == 3) f.t = PULSE_SLOT(clamp(int(samp.z * 5.0), 0, 4));   /* each beat its own */
    else f.t = PULSE_SLOT(0);                      /* 2: one for all */
    f.scroll = false;
    f.use_palette = f.use_palette && PULSE_RAINBOW == 0.0;
    if(!f.use_palette) f.t -= u_layer.hue_scroll / 360.0; /* stays as it is */
}

/* band: how a height band shifts the colours, and how close together it puts them. */
vec3 volumeColor(vec3 samp, vec2 band)
{
    if(u_layer.finish == 0) return samp;
    if(u_layer.finish == 1)
    {
        /* saturation, value, hue */
        return (samp.y <= 1e-5) ? vec3(0.0) : hsv2rgb(samp.z * band.y + band.x + u_layer.hue_scroll / 360.0, samp.x, samp.y);
    }
    Finish f = readFinish(samp);
    if(u_layer.finish == 7) pulseColor(f, samp);
    f.t = f.t * band.y + band.x;
    if(f.use_palette && !f.scroll) f.t = thereAndBack(f.t);
    return finishColor(f);
}

vec3 layerColor(vec3 world, vec3 p01)
{
    vec3 samp = volumeSample(p01);
    if(u_layer.finish == 7) samp.x = min(samp.x * PULSE_BOOST, 1.0);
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
