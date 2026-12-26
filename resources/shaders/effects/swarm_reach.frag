// SPDX-License-Identifier: GPL-2.0-or-later
/* The light that gets here from every part of the room: less with the square of how far off it is. */
void main()
{
    vec2 at = floor(gl_FragCoord.xy);
    float layer = floor(at.y / float(kSwarmReach));
    vec3 p = (vec3(at.x, at.y - layer * float(kSwarmReach), layer) + 0.5) / float(kSwarmReach) * u_shape.xyz;
    vec3 cell = u_shape.xyz / float(kSwarmCoarse);
    float near = dot(cell, cell) / 3.0;
    vec4 sum = vec4(0.0);
    KEEP_LOOP for(int i = 0; i < kSwarmCoarse * kSwarmCoarse * kSwarmCoarse; ++i)
    {
        ivec3 c = ivec3(i % kSwarmCoarse, i / kSwarmCoarse % kSwarmCoarse, i / (kSwarmCoarse * kSwarmCoarse));
        vec3 way = (vec3(c) + 0.5) * cell - p;
        sum += texelFetch(u_coarse, ivec2(c.x, c.z * kSwarmCoarse + c.y), 0) / (dot(way, way) + near);
    }
    frag_color = sum * cell.x * cell.y * cell.z;
}
