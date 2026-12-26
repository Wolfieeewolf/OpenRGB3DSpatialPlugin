// SPDX-License-Identifier: GPL-2.0-or-later
/* The volume with bigger cells: each is the mean of what was in it. */
void main()
{
    ivec2 at = ivec2(gl_FragCoord.xy);
    int step = kSwarmFine / kSwarmCoarse;
    ivec3 cell = ivec3(at.x, at.y % kSwarmCoarse, at.y / kSwarmCoarse) * step;
    vec4 sum = vec4(0.0);
    KEEP_LOOP for(int z = 0; z < step; ++z)
    {
        KEEP_LOOP for(int y = 0; y < step; ++y)
        {
            KEEP_LOOP for(int x = 0; x < step; ++x)
            {
                ivec3 c = cell + ivec3(x, y, z);
                sum += texelFetch(u_fine, ivec2(c.x, c.z * kSwarmFine + c.y), 0);
            }
        }
    }
    frag_color = sum / float(step * step * step);
}
