// SPDX-License-Identifier: GPL-2.0-or-later
/* Room grid layer: a flat picture projected into the room (see grid_layer.glsl). */
/* Mirror of ShaderField::SampleUv - keep in sync. Returns false when the LED path
   would leave the point unlit (uv outside [0,1] on non-wrapping projections). */
bool projectUv(int mode, vec3 n, out vec2 uv)
{
    const float TWO_PI = 6.2831853;
    float u = 0.5;
    float v = 0.5;
    bool wrap_u = false;
    if(mode == 0)      { u = n.x; v = n.z; }              /* floor */
    else if(mode == 1) { u = n.x; v = n.y; }              /* front wall */
    else if(mode == 2) { u = 1.0 - n.z; v = n.y; }        /* left wall */
    else if(mode == 4) { u = n.x; v = 1.0 - n.z; }        /* ceiling */
    else if(mode == 5) { u = 1.0 - n.x; v = n.y; }        /* back wall */
    else if(mode == 6) { u = n.z; v = n.y; }              /* right wall */
    else if(mode == 7)                                     /* cylinder around Y */
    {
        u = atan(n.z * 2.0 - 1.0, n.x * 2.0 - 1.0) / TWO_PI + 0.5;
        v = n.y;
        wrap_u = true;
    }
    else if(mode == 8)                                     /* radial floor */
    {
        vec2 r = vec2(n.x, n.z) * 2.0 - 1.0;
        u = atan(r.y, r.x) / TWO_PI + 0.5;
        /* Match CPU: /sqrt 2 so box corners are v=1 (full occupancy), not an inscribed disc. */
        v = length(r) * 0.70710678;
        wrap_u = true;
    }
    else if(mode == 9 || mode == 10)                       /* triplanar / cube face */
    {
        vec3 a = abs(n - 0.5);
        if(a.x >= a.y && a.x >= a.z)      { u = (n.x >= 0.5) ? n.z : (1.0 - n.z); v = n.y; }
        else if(a.y >= a.x && a.y >= a.z) { u = n.x; v = (n.y >= 0.5) ? (1.0 - n.z) : n.z; }
        else                              { u = (n.z >= 0.5) ? (1.0 - n.x) : n.x; v = n.y; }
    }
    else if(mode == 3)                                     /* sphere from origin */
    {
        vec3 r = n * 2.0 - 1.0;
        float len = length(r);
        if(len >= 1e-4)
        {
            r /= len;
            u = atan(r.z, r.x) / TWO_PI + 0.5;
            v = asin(clamp(r.y, -1.0, 1.0)) / 3.14159265 + 0.5;
            wrap_u = true;
        }
    }
    if(wrap_u) u = fract(u);
    uv = vec2(u, v);
    return !(u < 0.0 || u > 1.0 || v < 0.0 || v > 1.0);
}

vec3 layerColor(vec3 world, vec3 p01)
{
    vec2 uv;
    if(!projectUv(u_layer.projection, p01, uv))
    {
        return vec3(0.0);
    }
    /* Frame rows are uploaded top-first; the LED path reads row (1 - v). */
    return textureLod(u_atlas, vec2(uv.x, 1.0 - uv.y), 0.0).rgb * u_layer.brightness;
}
