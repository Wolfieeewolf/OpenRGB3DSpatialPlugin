// SPDX-License-Identifier: GPL-2.0-or-later
/* The names an author's shader can use besides the vfx words. Filled in by GpuField. */
UNIFORMS(0) Field
{
    ivec4 u_run;
    float u_time;       /* seconds, scaled by Speed */
    float u_res;        /* volume: cells along one edge */
    vec2 u_resolution;  /* the whole picture */
    float u_params[64];
};
#define u_atlas u_resolution
#define u_width u_resolution.x
TEXTURE(1) sampler2D u_points;
TEXTURE(2) sampler2D u_media;
