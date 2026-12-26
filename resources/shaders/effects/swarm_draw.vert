// SPDX-License-Identifier: GPL-2.0-or-later
/* One rectangle for every layer of the volume that a particle reaches (see swarm.glsl). */
layout(location = 0) flat out vec4 v_from;  /* place * u_shape, radius */
layout(location = 1) flat out vec4 v_way;   /* from there to the end of the tail, layer */
layout(location = 2) flat out vec3 v_light;

const float kSwarmFine = 64.0;
const int kSwarmLayers = 24; /* GpuField.cpp */

void main()
{
    int i = INSTANCE_ID / kSwarmLayers;
    vec4 a = particle(i, 0);
    vec4 b = particle(i, 1);
    vec4 c = particle(i, 2);
    vec3 tail = c.w > 0.5 ? c.xyz : a.xyz;

    /* Never smaller than the cells can show; it gets dimmer instead. */
    float cell = max(u_shape.x, max(u_shape.y, u_shape.z)) / kSwarmFine;
    float radius = max(a.w, 0.8 * cell);
    float share = min(a.w / radius, 1.0);

    vec3 margin = 2.2 * radius / u_shape.xyz;
    vec3 low = min(a.xyz, tail) - margin;
    vec3 high = max(a.xyz, tail) + margin;
    float first = max(ceil(low.z * kSwarmFine - 0.5), 0.0);
    float last = min(floor(high.z * kSwarmFine - 0.5), kSwarmFine - 1.0);
    /* A tail through more layers than there are: its middle. */
    first += max(ceil(0.5 * (last - first + 1.0 - float(kSwarmLayers))), 0.0);
    float layer = first + float(INSTANCE_ID % kSwarmLayers);

    v_from = vec4(a.xyz * u_shape.xyz, radius);
    v_way = vec4((tail - a.xyz) * u_shape.xyz, layer);
    v_light = vec3(1.0, b.yz) * b.x * share * share;

    bool shown = b.x > 0.0 && layer <= last && all(lessThan(low, vec3(1.0))) && all(greaterThan(high, vec3(0.0)));
    int corner = VERTEX_ID < 3 ? VERTEX_ID : 6 - VERTEX_ID; /* 0 1 2, 3 2 1 */
    vec2 at = clamp(mix(low.xy, high.xy, vec2(corner & 1, corner >> 1)), 0.0, 1.0);
    vec2 place = vec2(at.x, (layer + at.y) / kSwarmFine) * 2.0 - 1.0;
    gl_Position = shown ? vec4(place.x, place.y * float(u_run.z), 0.0, 1.0) : vec4(2.0, 2.0, 0.0, 1.0);
}
