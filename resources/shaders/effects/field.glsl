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
};
#define u_atlas u_resolution
#define u_width u_resolution.x
TEXTURE(1) sampler2D u_points;
TEXTURE(2) sampler2D u_media;
/* What particleMain worked out for particle i this frame; n = 0..3: its a, b, c or d. */
#ifdef PARTICLES
TEXTURE(3) sampler2D u_particles;
vec4 particle(int i, int n) { return texelFetch(u_particles, ivec2(i, n), 0); }
#else
vec4 particle(int i, int n) { return vec4(0.0); }
#endif
