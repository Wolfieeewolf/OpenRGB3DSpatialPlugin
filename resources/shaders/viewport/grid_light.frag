// SPDX-License-Identifier: GPL-2.0-or-later
/* Room grid, Real light: the colour of every grid point, one texel per point. */
UNIFORMS(0) Light
{
    int u_light_count;
    float u_reach;
    float u_exposure;
    float u_floor;
};
TEXTURE(1) sampler2D u_points;
TEXTURE(2) sampler2D u_lights;
TEXTURE(3) sampler2D u_colors;
layout(location = 0) out vec4 frag_color;
#include "room_light.glsl"

void main()
{
    vec3 position = texelFetch(u_points, ivec2(gl_FragCoord.xy), 0).xyz;
    vec3 light = vec3(0.0);
    KEEP_LOOP for(int i = 0; i < u_light_count; ++i)
    {
        light += lightAt(i, position, u_reach, 0.09, true);
    }
    frag_color = vec4(pow(toneMap(light, u_exposure), vec3(1.0 / 2.2)) + vec3(u_floor), 1.0);
}
