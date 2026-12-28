// SPDX-License-Identifier: GPL-2.0-or-later
/* After the author's volumeMain(out vec4 out_color, in vec3 p01): at the points, or as slices one above the
   other for the room grid: row (slice * u_res + y) holds p01 = (x, y, slice) / u_res. */
float roomFold(float t) { return 1.0 - abs(mod(t, 2.0) - 1.0); }

/* Which part of the look a place in the box shows. RoomLayout.h has the same for the places of lights. */
vec3 roomLayoutAt(int mode, vec3 p)
{
    vec3 l = p * 2.0 - 1.0;
    float around = dot(l.xz, l.xz) < 1e-8 ? 0.0 : atan(l.z, l.x) / 6.2831853;
    if(mode == 1) return vec3(1.0 - roomFold(2.0 * around), p.y, 1.0 - max(abs(l.x), abs(l.z)));
    if(mode == 2) return vec3(min(length(l.xz) / 1.4142, 1.0), p.y, roomFold(2.0 * around));
    if(mode == 3) return vec3(abs(l.x), p.yz);
    if(mode == 4) return vec3(abs(l.x), p.y, abs(l.z));
    if(mode == 5) return vec3(p.x, 1.0 - abs(l.y), p.z);
    if(mode == 6) return vec3(p.x, 1.0 - p.y, p.z);
    if(mode == 7) return p.yxz;
    if(mode == 8) return p.xzy;
    return p;
}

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
    volumeMain(c, roomLayoutAt(u_room_layout, clamp(p01, 0.0, 1.0)));
    bool lit = u_run.y == 0 || i < u_run.y;
    frag_color = lit ? vec4(clamp(c.rgb, 0.0, 1.0), 1.0) : vec4(0.0);
}
