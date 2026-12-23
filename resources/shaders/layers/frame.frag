// SPDX-License-Identifier: GPL-2.0-or-later
/* Effect layer: a flat picture projected into the room (see layer.glsl). For the lights the author's
   shader has just been run at the very same points. */
#include "project.glsl"
vec3 layerColor(vec3 world, vec3 p01)
{
    vec2 uv;
    if(!projectUv(u_layer.projection, p01, uv))
    {
        return vec3(0.0);
    }
#ifdef LIGHTS
    return texelFetch(u_atlas, ivec2(gl_FragCoord.xy), 0).rgb * u_layer.brightness;
#else
    return textureLod(u_atlas, uv, 0.0).rgb * u_layer.brightness;
#endif
}
