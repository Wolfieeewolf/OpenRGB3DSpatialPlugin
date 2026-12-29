// SPDX-License-Identifier: GPL-2.0-or-later
/* The names an author's shader can use besides the vfx words. Filled in by GpuField. */
UNIFORMS(0) Field
{
    ivec4 u_run;
    float u_time;       /* seconds, scaled by Speed */
    float u_res;        /* volume: cells along one edge */
    vec2 u_resolution;  /* the whole picture */
    float u_params[64];
    vec4 u_place[3];    /* from where a point is to 0..1 in the box: rows */
    int u_projection;   /* from there to the flat picture (project.glsl); -1: the points are that already */
    int u_room_layout;  /* how the look is laid out in the box (volume.glsl) */
    vec4 u_lights[32];  /* xyz: places of lights, spread evenly over all of them and in their order, 0..1 in the box; the first u_light_count */
    vec4 u_lights_low;  /* xyz: the box to fill, 0..1: round the lights, or all of the room ("Effect fills", or no lights are known) */
    vec4 u_lights_high; /* w of low: how many places; w of high: the usual gap between them, measured like u_shape */
    vec4 u_shape;       /* xyz: how long the box is each way. p01 * u_shape.xyz measures the same in every direction */
    vec4 u_press_info;  /* key and button presses (global: presses). x: how many, y: how much is going on, 0..1, z: the newest one's number, gliding */
    vec4 u_presses[64]; /* two each, newest first. xyz: where, 0..1 in the box, w: its age in u_time's seconds.
                           Then real seconds since it was let go (0: still held), the gap between the lights of its
                           device and how big that is (both measured like u_shape), and its number */
    ivec4 u_screen_info; /* x: how many screens (global: screens) */
    vec4 u_screens[24]; /* six each, read with the functions below */
};
#define u_press_count int(u_press_info.x)
#define u_screen_count u_screen_info.x
#define u_atlas u_resolution
#define u_width u_resolution.x
#define u_light_count int(u_lights_low.w)
#define u_light_gap u_lights_high.w
TEXTURE(1) sampler2D u_points;
TEXTURE(2) sampler2D u_media;
/* A place seen from screen k, in metres from the middle of its picture. x: to the right, y: up, z: out of the
   screen, towards who looks at it. */
vec3 screenPlace(int k, vec3 p01)
{
    vec4 p = vec4(p01, 1.0);
    return vec3(dot(u_screens[k * 6], p), dot(u_screens[k * 6 + 1], p), dot(u_screens[k * 6 + 2], p));
}
/* Half of its width and height, in metres. */
vec2 screenHalf(int k) { return u_screens[k * 6 + 3].xy; }
/* What the user set for it, 0..1: how far its light goes, and how bright it is. */
float screenReach(int k) { return u_screens[k * 6 + 3].z; }
float screenBright(int k) { return u_screens[k * 6 + 3].w; }
/* u_media with screens (Screens.cpp): 256 rows each. Left the picture, right four rows of twelve small ones. */
vec4 screenTexel(vec2 corner, vec2 size, vec2 uv)
{
    vec2 at = corner + clamp(vec2(uv.x, 1.0 - uv.y) * size, vec2(0.5), max(size - 0.5, vec2(0.5)));
    return textureLod(u_media, at / vec2(textureSize(u_media, 0)), 0.0);
}
/* The colour of its picture, uv 0..1 with v up. a: 0 where the user wants nothing shown, and black there. */
vec4 screenAt(int k, vec2 uv) { return screenTexel(vec2(0.0, float(256 * k)), u_screens[k * 6 + 4].xy, uv); }
vec4 screenCell(int k, vec2 uv, int n)
{
    return screenTexel(vec2(float(256 + 64 * (n % 12)), float(256 * k + 64 * (n / 12))), u_screens[k * 6 + 4].zw, uv);
}
/* How many seconds its picture takes to roll out to the farthest place; 0 is everywhere at once. */
float screenWave(int k) { return u_screens[k * 6 + 5].x; }
/* The same soft and calm, as it was when the wave left that arrives now `away` (0..1) of the farthest place. */
vec4 screenSoft(int k, vec2 uv, float away)
{
    vec4 wave = u_screens[k * 6 + 5];
    float ago = clamp(away, 0.0, 1.0) * wave.x;
    if(ago <= 0.0) return screenCell(k, uv, 0);
    if(ago < wave.z) return mix(screenCell(k, uv, 0), screenCell(k, uv, 1), ago / wave.z);
    float n = min(1.0 + (ago - wave.z) / max(wave.y, 1e-4), 46.0);
    return mix(screenCell(k, uv, int(n)), screenCell(k, uv, int(n) + 1), fract(n));
}
/* What particleMain worked out for particle i this frame; n = 0..3: its a, b, c or d. */
#ifdef PARTICLES
TEXTURE(3) sampler2D u_particles;
vec4 particle(int i, int n) { return texelFetch(u_particles, ivec2(i % 256, i / 256 * 4 + n), 0); }
#else
vec4 particle(int i, int n) { return vec4(0.0); }
#endif
#ifdef SWARM
#include "effects/swarm.glsl"
#else
vec3 particlesAt(vec3 p01) { return vec3(0.0); }
vec3 particlesLight(vec3 p01) { return vec3(0.0); }
#endif
