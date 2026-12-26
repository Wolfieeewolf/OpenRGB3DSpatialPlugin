// SPDX-License-Identifier: GPL-2.0-or-later
#include "project.glsl"
/* After the author's spatialMain(out vec4 out_color, in vec2 frag_coord): at the points, or the whole picture. */
void main()
{
    int i = runPoint(u_run);
    vec2 at = gl_FragCoord.xy;
    if(u_run.y != 0)
    {
        vec4 p = vec4(LIST(u_points, clamp(i, 0, u_run.y - 1)).xyz, 1.0);
        vec2 uv = p.xy;
        if(u_projection >= 0)
        {
            projectUv(u_projection, clamp(vec3(dot(u_place[0], p), dot(u_place[1], p), dot(u_place[2], p)), 0.0, 1.0), uv);
        }
        at = clamp(uv, 0.0, 1.0) * u_resolution;
    }
    vec4 c = vec4(0.0);
    spatialMain(c, at);
    bool lit = u_run.y == 0 || i < u_run.y;
    frag_color = lit ? vec4(clamp(c.rgb, 0.0, 1.0), 1.0) : vec4(0.0);
}
