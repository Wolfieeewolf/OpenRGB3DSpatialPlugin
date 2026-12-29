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
};
#define u_press_count int(u_press_info.x)
#define u_atlas u_resolution
#define u_width u_resolution.x
#define u_light_count int(u_lights_low.w)
#define u_light_gap u_lights_high.w
TEXTURE(1) sampler2D u_points;
TEXTURE(2) sampler2D u_media;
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
