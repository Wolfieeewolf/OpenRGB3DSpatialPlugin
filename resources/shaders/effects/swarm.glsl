// SPDX-License-Identifier: GPL-2.0-or-later
/* Thousands of particles that glow. particleMain gives for each:
     a = its place in the box (0..1), its radius (measured as p01 * u_shape.xyz)
     b = how much light (0: none), its place on the colours, how white hot
     c = where its tail ends (0..1), 1 when it has one
   They are drawn into a volume (swarm_draw), that is made coarse (swarm_coarse), and from there the light
   that reaches every part of the room is added up (swarm_reach). Volumes lie as slices one above the other.
   SWARM says how many of these volumes there are to read. Each holds light, light * colour, light * heat. */
const int kSwarmFine   = 64; /* GpuField.cpp has the same numbers */
const int kSwarmCoarse = 8;
const int kSwarmReach  = 16;

TEXTURE(4) sampler2D u_fine;
#if SWARM >= 2
TEXTURE(5) sampler2D u_coarse;
#endif
#if SWARM >= 3
TEXTURE(6) sampler2D u_reach;

vec4 swarmRead(sampler2D slices, int edge, vec3 p01)
{
    float n = float(edge);
    vec3 at = clamp(p01 * n - 0.5, 0.0, n - 1.0);
    float low = min(floor(at.z), n - 2.0);
    vec2 uv = vec2(at.x + 0.5, (low * n + at.y + 0.5) / n) / n;
    return mix(textureLod(slices, uv, 0.0), textureLod(slices, uv + vec2(0.0, 1.0 / n), 0.0), at.z - low);
}

/* x = light, y = its place on the colours, z = how white hot. */
vec3 swarmLight(vec4 sum) { return vec3(sum.x, sum.yz / max(sum.x, 1e-5)); }

/* The particles that are here. */
vec3 particlesAt(vec3 p01) { return swarmLight(swarmRead(u_fine, kSwarmFine, p01)); }
/* The light that gets here from all of them. */
vec3 particlesLight(vec3 p01) { return swarmLight(swarmRead(u_reach, kSwarmReach, p01)); }
#endif
