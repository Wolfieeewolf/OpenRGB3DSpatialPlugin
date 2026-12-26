// SPDX-License-Identifier: GPL-2.0-or-later
/* How much of the particle is in this cell. */
layout(location = 0) flat in vec4 v_from;
layout(location = 1) flat in vec4 v_way;
layout(location = 2) flat in vec3 v_light;

void main()
{
    const float n = 64.0;
    vec3 p = vec3(gl_FragCoord.x, gl_FragCoord.y - v_way.w * n, v_way.w + 0.5) / n * u_shape.xyz;
    vec3 way = v_way.xyz;
    float along = clamp(dot(p - v_from.xyz, way) / max(dot(way, way), 1e-8), 0.0, 1.0);
    vec3 off = p - v_from.xyz - way * along;
    float glow = v_light.x * exp(-dot(off, off) / (v_from.w * v_from.w)) * (1.0 - 0.85 * along);
    frag_color = vec4(glow, glow * v_light.yz / max(v_light.x, 1e-6), 0.0);
}
