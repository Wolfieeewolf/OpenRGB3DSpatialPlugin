// SPDX-License-Identifier: GPL-2.0-or-later
/* Emitter + relay receivers: the colour of each, in the light of the emitters (RelayReceivers.cpp). */
#include "effects/points.glsl"
UNIFORMS(0) Relay
{
    ivec4 u_run;
    int u_light_count;
    int u_shadows;
    float u_reach;
    float u_core2;
    float u_exposure;
};
TEXTURE(1) sampler2D u_receivers; /* two entries each: place and how open the room is there; row in u_housings or -1 */
TEXTURE(2) sampler2D u_lights;
TEXTURE(3) sampler2D u_colors;
TEXTURE(4) sampler2D u_housings;  /* ray maps: which ways a receiver can see out of its own device */
#include "room_light.glsl"

void main()
{
    int i = runPoint(u_run);
    frag_color = vec4(0.0);
    if(i >= u_run.y) return;
    vec4 receiver = LIST(u_receivers, i * 2);
    int housing = int(LIST(u_receivers, i * 2 + 1).x);
    vec3 light = vec3(0.0);
    KEEP_LOOP for(int k = 0; k < u_light_count; ++k)
    {
        vec3 one = lightAt(k, receiver.xyz, u_reach, u_core2, u_shadows != 0);
        if(housing >= 0 && one != vec3(0.0))
        {
            vec3 d = texelFetch(u_lights, ivec2(0, k), 0).xyz - receiver.xyz;
            float dist = length(d);
            if(dist > 1e-4) one *= rayOpen(u_housings, housing, 0, d / dist, dist - 0.02 * u_reach);
        }
        light += one;
    }
    vec3 c = clamp(toneMap(light, u_exposure) * receiver.w, 0.0, 1.0);
    /* To display values: eight bits of linear light would show steps where it is dark. */
    frag_color = vec4(mix(c * 12.92, 1.055 * pow(max(c, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c)), 1.0);
}
