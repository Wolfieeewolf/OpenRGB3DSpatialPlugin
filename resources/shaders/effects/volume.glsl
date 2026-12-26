// SPDX-License-Identifier: GPL-2.0-or-later
/* After the author's volumeMain(out vec4 out_color, in vec3 p01): at the points, or as slices one above the
   other for the room grid: row (slice * u_res + y) holds p01 = (x, y, slice) / u_res. */
void main()
{
    int i = runPoint(u_run);
    vec3 p01;
    if(u_run.y == 0)
    {
        vec2 cell = floor(gl_FragCoord.xy);
        float slice = floor(cell.y / u_res);
        p01 = (vec3(cell.x, cell.y - slice * u_res, slice) + 0.5) / u_res;
    }
    else
    {
        vec4 at = vec4(LIST(u_points, clamp(i, 0, u_run.y - 1)).xyz, 1.0);
        p01 = vec3(dot(u_place[0], at), dot(u_place[1], at), dot(u_place[2], at));
    }
    vec4 c = vec4(0.0);
    volumeMain(c, clamp(p01, 0.0, 1.0));
    bool lit = u_run.y == 0 || i < u_run.y;
    frag_color = lit ? vec4(clamp(c.rgb, 0.0, 1.0), 1.0) : vec4(0.0);
}
