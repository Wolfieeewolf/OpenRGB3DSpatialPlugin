// SPDX-License-Identifier: GPL-2.0-or-later
/* How lit LEDs light the room: RoomLight.h says what is modelled. Shared by the Real light room grid
   (viewport/grid_light.frag) and the Emitter + relay receivers (effects/relay.frag), so the grid
   shows what the receivers get. The shader that includes this has u_lights, a row for each light:
   its place, then its ray map; and u_colors, a texel for each: its linear colour. */
const int kRes = 6; /* RoomLight::kRayMapRes */

/* How far the light gets along ray k (RoomLight::RayMapDirection), four to a texel. */
float rayDepth(sampler2D rays, int row, int first, int k)
{
    return texelFetch(rays, ivec2(first + k / 4, row), 0)[k - (k / 4) * 4];
}

/* 0..1: how much gets `dist` far in direction dn. Between the four nearest rays, so that the
   edges of shadows are soft. */
float rayOpen(sampler2D rays, int row, int first, vec3 dn, float dist)
{
    vec3 a = abs(dn);
    int face;
    vec2 on;
    if(a.x >= a.y && a.x >= a.z)
    {
        face = dn.x >= 0.0 ? 0 : 1;
        on = dn.yz / a.x;
    }
    else if(a.y >= a.z)
    {
        face = dn.y >= 0.0 ? 2 : 3;
        on = dn.xz / a.y;
    }
    else
    {
        face = dn.z >= 0.0 ? 4 : 5;
        on = dn.xy / a.z;
    }
    vec2 at = clamp((on + 1.0) * 0.5 * float(kRes) - 0.5, 0.0, float(kRes - 1));
    ivec2 lo = ivec2(at);
    ivec2 hi = min(lo + 1, ivec2(kRes - 1));
    vec2 part = at - vec2(lo);
    int base = face * kRes * kRes;
    float a00 = step(dist, rayDepth(rays, row, first, base + lo.y * kRes + lo.x));
    float a10 = step(dist, rayDepth(rays, row, first, base + lo.y * kRes + hi.x));
    float a01 = step(dist, rayDepth(rays, row, first, base + hi.y * kRes + lo.x));
    float a11 = step(dist, rayDepth(rays, row, first, base + hi.y * kRes + hi.x));
    return mix(mix(a00, a10, part.x), mix(a01, a11, part.x), part.y);
}

/* What light i brings to a place, linear. core2: the squared size of its soft middle, as a part of the reach. */
vec3 lightAt(int i, vec3 place, float reach, float core2, bool shadows)
{
    vec3 color = texelFetch(u_colors, ivec2(i, 0), 0).rgb;
    vec3 d = place - texelFetch(u_lights, ivec2(0, i), 0).xyz;
    float d2 = dot(d, d) / (reach * reach);
    if(d2 >= 1.0 || color.r + color.g + color.b <= 1e-5)
    {
        return vec3(0.0);
    }
    /* 1 / distance squared, gently brought to nothing at the reach. */
    float window = 1.0 - d2 * d2;
    float amount = window * window / (1.0 + d2 / max(core2, 1e-6));
    float dist = sqrt(d2) * reach;
    if(shadows && dist > 1e-4)
    {
        amount *= rayOpen(u_lights, i, 1, d / dist, dist - 0.02 * reach);
    }
    return color * amount;
}

/* Linear light, 0..1, as a screen or a LED shows it (sRGB). */
vec3 toDisplay(vec3 c)
{
    return mix(c * 12.92, 1.055 * pow(max(c, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

/* Linear light to 0..1; the hue stays. */
vec3 toneMap(vec3 light, float exposure)
{
    float most = max(light.r, max(light.g, light.b));
    return most > 1e-6 ? light * ((1.0 - exp(-most * exposure)) / most) : vec3(0.0);
}
