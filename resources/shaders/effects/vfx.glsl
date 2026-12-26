// SPDX-License-Identifier: GPL-2.0-or-later
/* Words every effect shader can use (Volume, Action fields, Shader Field, strips): the engines put this file
   in front of the author's text. Opt-in; the vfx prefix keeps clear of a look's own helpers. ActionScript.cpp
   mirrors the ones scripts can call.
   Quality bar: vfxDetailWidth maps Detail 0..1 calm and soft to hologram sharp. Prefer vfxCoreRim / vfxShell
   over one fat blob. */
float vfxSaturate(float x) { return clamp(x, 0.0, 1.0); }
/* Random 0..1. No sin(): each graphics API rounds that differently, and the noise moved with it. The last
   bits of what comes in are rounded away for the same reason. */
float vfxMix01(uint h)
{
    h ^= h >> 16u;
    h *= 0x7feb352du;
    h ^= h >> 15u;
    h *= 0x846ca68bu;
    h ^= h >> 16u;
    return float(h & 0xFFFFFFu) / 16777215.0;
}
uint vfxKey(float n) { return (floatBitsToUint(n) + 32u) >> 6u; }
float vfxHash11(float n) { return vfxMix01(vfxKey(n) * 73856093u); }
float vfxHash21(vec2 p) { return vfxMix01((vfxKey(p.x) * 73856093u) ^ (vfxKey(p.y) * 19349663u)); }
float vfxHash31(vec3 p)
{
    return vfxMix01((vfxKey(p.x) * 73856093u) ^ (vfxKey(p.y) * 19349663u) ^ (vfxKey(p.z) * 83492791u));
}
/* The same noise as a script's noise(): see ActionScript.cpp. */
float vfxCorner(ivec3 c)
{
    return vfxMix01((uint(c.x) * 73856093u) ^ (uint(c.y) * 19349663u) ^ (uint(c.z) * 83492791u));
}
float vfxNoise3(vec3 p)
{
    ivec3 c = ivec3(floor(p));
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    vec4 front = vec4(vfxCorner(c), vfxCorner(c + ivec3(1, 0, 0)),
                     vfxCorner(c + ivec3(0, 1, 0)), vfxCorner(c + ivec3(1, 1, 0)));
    vec4 back = vec4(vfxCorner(c + ivec3(0, 0, 1)), vfxCorner(c + ivec3(1, 0, 1)),
                    vfxCorner(c + ivec3(0, 1, 1)), vfxCorner(c + ivec3(1, 1, 1)));
    vec4 m = mix(front, back, f.z);
    return mix(mix(m.x, m.y, f.x), mix(m.z, m.w, f.x), f.y);
}
float vfxFbm3(vec3 p, float octaves_f)
{
    float sum = 0.0;
    float amp = 0.5;
    float tot = 0.0;
    vec3 q = p;
    for(int o = 0; o < 5; ++o)
    {
        float on = 1.0 - step(octaves_f, float(o));
        sum += amp * vfxNoise3(q) * on;
        tot += amp * on;
        amp *= 0.5;
        q *= 2.03;
    }
    return sum / max(tot, 1e-4);
}
float vfxRidge3(vec3 p, float octaves_f)
{
    float sum = 0.0;
    float amp = 0.5;
    float tot = 0.0;
    vec3 q = p;
    for(int o = 0; o < 4; ++o)
    {
        float on = 1.0 - step(octaves_f, float(o));
        float n = vfxNoise3(q);
        sum += amp * (1.0 - abs(n * 2.0 - 1.0)) * on;
        tot += amp * on;
        amp *= 0.5;
        q *= 2.07;
    }
    return sum / max(tot, 1e-4);
}
vec3 vfxDomainWarp(vec3 p, float t, float amp)
{
    vec3 q = p;
    q.x += amp * (vfxNoise3(p + vec3(0.0, t, 1.7)) * 2.0 - 1.0);
    q.y += amp * (vfxNoise3(p + vec3(2.1, t * 1.1, 0.0)) * 2.0 - 1.0);
    q.z += amp * (vfxNoise3(p + vec3(t * 0.9, 4.3, 0.0)) * 2.0 - 1.0);
    return q;
}
float vfxDetailWidth(float detail01)
{
    float d = vfxSaturate(detail01);
    return mix(0.090, 0.010, pow(d, 0.50));
}
float vfxSoftBand(float dist, float soft)
{
    float s = max(soft, 0.008);
    return exp(-(dist * dist) / (s * s));
}
float vfxCoreRim(float dist, float soft)
{
    float s = max(soft, 0.008);
    float core = exp(-(dist * dist) / (s * s * 0.28));
    float rim = exp(-(dist * dist) / (s * s * 1.20)) * 0.42;
    return vfxSaturate(core + rim);
}
float vfxStreak(vec3 dlt, vec3 dir, float soft_along, float soft_side)
{
    float dn = length(dir);
    vec3 u = (dn > 1e-4) ? (dir / dn) : vec3(0.0, 0.0, 1.0);
    float along = dot(dlt, u);
    float side = length(dlt - u * along);
    float a = max(soft_along, 0.010);
    float b = max(soft_side, 0.008);
    float head = exp(-(along * along) / (a * a * 0.45));
    float trail = exp(-(along * along) / (a * a * 2.6)) * step(along, 0.0);
    return vfxSaturate(max(head, trail * 0.62) * exp(-(side * side) / (b * b)));
}

float vfxSdSphere(vec3 p, float r) { return length(p) - r; }
float vfxSdBox(vec3 p, vec3 b)
{
    vec3 q = abs(p) - b;
    return length(max(q, 0.0)) + min(max(q.x, max(q.y, q.z)), 0.0);
}
float vfxSdRoundBox(vec3 p, vec3 b, float r)
{
    vec3 q = abs(p) - b;
    return length(max(q, 0.0)) + min(max(q.x, max(q.y, q.z)), 0.0) - r;
}
float vfxSdTorus(vec3 p, vec2 t)
{
    vec2 q = vec2(length(p.xz) - t.x, p.y);
    return length(q) - t.y;
}
float vfxSdCapsule(vec3 p, vec3 a, vec3 b, float r)
{
    vec3 pa = p - a;
    vec3 ba = b - a;
    float h = vfxSaturate(dot(pa, ba) / max(dot(ba, ba), 1e-6));
    return length(pa - ba * h) - r;
}
float vfxSdPlane(vec3 p, vec3 n, float h)
{
    return dot(p, normalize(n)) + h;
}
float vfxSdOctahedron(vec3 p, float s)
{
    p = abs(p);
    return (p.x + p.y + p.z - s) * 0.57735027;
}
float vfxSdHexPrism(vec3 p, vec2 h)
{
    vec3 k = vec3(-0.8660254, 0.5, 0.57735);
    p = abs(p);
    p.xy -= 2.0 * min(dot(k.xy, p.xy), 0.0) * k.xy;
    vec2 d = vec2(length(p.xy - vec2(clamp(p.x, -k.z * h.x, k.z * h.x), h.x)) * sign(p.y - h.x),
                  p.z - h.y);
    return min(max(d.x, d.y), 0.0) + length(max(d, 0.0));
}
float vfxSmoothMin(float a, float b, float k)
{
    float h = vfxSaturate(0.5 + 0.5 * (b - a) / max(k, 1e-4));
    return mix(b, a, h) - k * h * (1.0 - h);
}
float vfxSmoothMax(float a, float b, float k)
{
    return -vfxSmoothMin(-a, -b, k);
}
float vfxShell(float sd, float soft) { return vfxCoreRim(abs(sd), soft); }
float vfxShellDetail(float sd, float detail01) { return vfxShell(sd, vfxDetailWidth(detail01)); }
vec3 vfxRotX(vec3 p, float a)
{
    float c = cos(a); float s = sin(a);
    return vec3(p.x, c * p.y - s * p.z, s * p.y + c * p.z);
}
vec3 vfxRotY(vec3 p, float a)
{
    float c = cos(a); float s = sin(a);
    return vec3(c * p.x + s * p.z, p.y, -s * p.x + c * p.z);
}
vec3 vfxRotZ(vec3 p, float a)
{
    float c = cos(a); float s = sin(a);
    return vec3(c * p.x - s * p.y, s * p.x + c * p.y, p.z);
}
vec2 vfxCurl2(vec2 p, float t)
{
    float e = 0.12;
    float n0 = vfxNoise3(vec3(p, t));
    float nx = vfxNoise3(vec3(p + vec2(e, 0.0), t));
    float ny = vfxNoise3(vec3(p + vec2(0.0, e), t));
    return vec2(ny - n0, n0 - nx) / e;
}
/* Swirling air: which way it goes here, about 1 long at most. It never piles up or thins out, so what drifts
   along with it stays spread like smoke does. */
vec3 vfxCurl3(vec3 p)
{
    const float e = 0.15;
    vec3 q = p + vec3(31.7, 17.3, 53.9);
    float a = vfxNoise3(p);
    float b = vfxNoise3(q);
    vec3 da = vec3(vfxNoise3(p + vec3(e, 0.0, 0.0)), vfxNoise3(p + vec3(0.0, e, 0.0)), vfxNoise3(p + vec3(0.0, 0.0, e))) - a;
    vec3 db = vec3(vfxNoise3(q + vec3(e, 0.0, 0.0)), vfxNoise3(q + vec3(0.0, e, 0.0)), vfxNoise3(q + vec3(0.0, 0.0, e))) - b;
    return cross(da, db) / (e * e);
}
float vfxPulse01(float t, float sharpness)
{
    float s = max(sharpness, 0.5);
    return pow(0.5 + 0.5 * sin(t), s);
}
float vfxEnvOnce(float prog01)
{
    float p = vfxSaturate(prog01);
    float attack = smoothstep(0.0, 0.12, p);
    float release = 1.0 - smoothstep(0.72, 1.0, p);
    return attack * release;
}
vec3 vfxHsv2rgb(vec3 c)
{
    vec3 rgb = clamp(abs(mod(c.x * 6.0 + vec3(0.0, 4.0, 2.0), 6.0) - 3.0) - 1.0, 0.0, 1.0);
    rgb = rgb * rgb * (3.0 - 2.0 * rgb);
    return c.z * mix(vec3(1.0), rgb, c.y);
}
vec3 vfxPalette3(float t, vec3 a, vec3 b, vec3 c)
{
    float x = vfxSaturate(t);
    return (x < 0.5) ? mix(a, b, x * 2.0) : mix(b, c, (x - 0.5) * 2.0);
}
vec3 vfxHeatRgb(float heat01)
{
    float h = vfxSaturate(heat01);
    return vfxPalette3(h, vec3(0.15, 0.02, 0.01), vec3(1.0, 0.35, 0.05), vec3(1.0, 0.95, 0.75));
}
/* A colour place that keeps moving without a jump: past the palette's last colour it walks back. For a scroll of
   0..1 that starts again, add 2 x the scroll. */
float vfxLoop01(float t) { return 1.0 - abs(mod(t, 2.0) - 1.0); }
/* Many lights at one spot: glows add up softly, and the colour glides over when another light takes the lead.
   Begin with vec3(0.0); then x = how bright, vfxLightHue = which colour. */
void vfxAddLight(inout vec3 sum, float value, float hue01)
{
    float v = vfxSaturate(value);
    float w = v * v * v;
    sum = vec3(max(sum.x, v) + 0.4 * min(sum.x, v) * (1.0 - max(sum.x, v)), sum.y + w * hue01, sum.z + w);
}
float vfxLightHue(vec3 sum) { return sum.y / max(sum.z, 1e-6); }

/* One of the lights' places, 0..1 in the box: r (0..1) picks which. Only when u_light_count > 0. */
vec3 vfxLightPlace(float r) { return u_lights[int(min(r * u_lights_low.w, u_lights_low.w - 1.0))].xyz; }

/* 1 where lights are, 0 well away from all of them (or when none are known): light that belongs on things
   rather than in the air shows there. */
float vfxLightsNear(vec3 p01)
{
    float gap = max(u_light_gap, 0.03);
    float nearest = 1e6;
    KEEP_LOOP for(int i = 0; i < u_light_count; ++i)
    {
        vec3 off = (p01 - u_lights[i].xyz) * u_shape.xyz;
        nearest = min(nearest, dot(off, off));
    }
    return smoothstep(2.2 * gap, 1.1 * gap, sqrt(nearest));
}
/* Length along the four walls, going on round the corners, for the wall nearest to a place; `off` is how far
   that wall is. Along the walls there is no seam, and a place in the middle of the room has one too. */
float vfxAlongWalls(vec3 p01, out float off)
{
    vec2 s = u_shape.xz;
    vec2 low = p01.xz * s;
    vec2 high = s - low;
    off = min(min(low.x, high.x), min(low.y, high.y));
    if(off == low.y)  return low.x - off * (1.0 - 2.0 * p01.x);
    if(off == high.x) return s.x + low.y - off * (1.0 - 2.0 * p01.z);
    if(off == high.y) return s.x + s.y + high.x - off * (2.0 * p01.x - 1.0);
    return 2.0 * s.x + s.y + high.y - off * (2.0 * p01.z - 1.0);
}
/* Which way a plain pattern runs through the room: 1 round the walls, 2 left to right, 3 floor to ceiling,
   4 front to back, 5 round the middle, 6 corner to corner, 7 from the middle out. turns: repeats in one unit
   of length (like u_shape); hue: loops of colour per repeat. x = repeats so far, y = place for vfxLoop01,
   z = repeats once round (1, 5) or 97. Round the room both close without a seam. */
vec3 vfxRun(int layout_id, vec3 p01, float turns, float hue)
{
    vec3 q = (p01 - 0.5) * u_shape.xyz;
    if(layout_id == 1 || layout_id == 5)
    {
        float way = 2.0 * (u_shape.x + u_shape.z);
        float off;
        float at = layout_id == 1 ? vfxAlongWalls(p01, off) / way : atan(q.z, q.x) / 6.2831853;
        float n = max(floor(turns * way + 0.5), 1.0);
        return vec3(at * n, at * 2.0 * max(floor(0.5 * hue * n + 0.5), 1.0), n);
    }
    float along = q.x;
    if(layout_id == 3) along = q.y;
    else if(layout_id == 4) along = q.z;
    else if(layout_id == 6) along = dot(q, normalize(u_shape.xyz));
    else if(layout_id == 7) along = length(q);
    return vec3(along * turns, along * turns * hue, 97.0);
}
