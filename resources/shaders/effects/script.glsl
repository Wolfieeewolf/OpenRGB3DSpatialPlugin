// SPDX-License-Identifier: GPL-2.0-or-later
/* Action .fx scripts on the GPU: the words a translated script calls (see TranslateToGlsl in ActionScript.cpp).
   Same maths as the interpreter there. */
UNIFORMS(0) Script
{
    ivec4 u_run;
    vec4 u_axis;     /* xyz: the clip's direction, w: how much of the intensity is left */
    vec4 u_color;    /* rgb 0..255, w: how many stops */
    vec4 u_stops[32]; /* rgb 0..255, w: where */
    vec4 u_scalars[5]; /* the clip's own values, four by four */
};
#define u_nstops int(u_color.w)
TEXTURE(1) sampler2D u_leds; /* five entries for each LED */

vec3 g_col;
bool g_off;
float g_sample_axis;

float fx_div(float a, float b) { return b == 0.0 ? 0.0 : a / b; }
float fx_not(float a) { return a == 0.0 ? 1.0 : 0.0; }
float fx_and(float a, float b) { return (a != 0.0 && b != 0.0) ? 1.0 : 0.0; }
float fx_or(float a, float b) { return (a != 0.0 || b != 0.0) ? 1.0 : 0.0; }
float fx_clamp(float v, float lo, float hi) { return min(max(v, lo), hi); }
float fx_sqrt(float a) { return sqrt(max(0.0, a)); }
float fx_atan2(float y, float x) { return (x == 0.0 && y == 0.0) ? 0.0 : atan(y, x); }
float fx_fmod(float a, float m) { return m == 0.0 ? 0.0 : a - m * trunc(a / m); }
uint fx_u(float v) { return v < 0.0 ? uint(int(v)) : uint(v); }
float fx_band(float a, float b) { return float(fx_u(a) & fx_u(b)); }
float fx_shr(float a, float b) { return float(fx_u(a) >> fx_u(b)); }
float fx_xor(float a, float b) { return float(fx_u(a) ^ fx_u(b)); }
uint fx_hashled(float led, float ms, float period)
{
    int p = max(1, int(period));
    uint x = uint(int(led)) * 374761393u + uint(int(ms) / p) * 668265263u;
    x = (x ^ (x >> 13u)) * 1274126177u;
    return x ^ (x >> 16u);
}
float fx_hash(float a, float b, float c) { return float(fx_hashled(a, b, c)); }
float fx_hash_phase(float a, float b, float c) { return float(fx_hashled(a, b, c) & 0xFFFFu) / 65535.0; }
float fx_hash_byte(float a, float b, float c, float d) { return float((fx_hashled(a, b, c) >> fx_u(d)) & 0xFFu) / 255.0; }
float fx_hash01u(uint h)
{
    h ^= h >> 16u;
    h *= 0x7feb352du;
    h ^= h >> 15u;
    h *= 0x846ca68bu;
    h ^= h >> 16u;
    return float(h & 0xFFFFFFu) / 16777215.0;
}
float fx_hash01(float a) { return fx_hash01u(fx_u(a)); }
float fx_hash01_mix(float a, float b, float c) { return fx_hash01u(fx_u(a) * fx_u(b) + fx_u(c)); }
float fx_corner(int x, int y, int z)
{
    return fx_hash01u((uint(x) * 73856093u) ^ (uint(y) * 19349663u) ^ (uint(z) * 83492791u));
}
float fx_noise(float x, float y, float z)
{
    int ix = int(floor(x));
    int iy = int(floor(y));
    int iz = int(floor(z));
    float fx = x - float(ix);
    float fy = y - float(iy);
    float fz = z - float(iz);
    float sx = fx * fx * (3.0 - 2.0 * fx);
    float sy = fy * fy * (3.0 - 2.0 * fy);
    float sz = fz * fz * (3.0 - 2.0 * fz);
    float x00 = mix(fx_corner(ix, iy, iz), fx_corner(ix + 1, iy, iz), sx);
    float x10 = mix(fx_corner(ix, iy + 1, iz), fx_corner(ix + 1, iy + 1, iz), sx);
    float x01 = mix(fx_corner(ix, iy, iz + 1), fx_corner(ix + 1, iy, iz + 1), sx);
    float x11 = mix(fx_corner(ix, iy + 1, iz + 1), fx_corner(ix + 1, iy + 1, iz + 1), sx);
    return mix(mix(x00, x10, sy), mix(x01, x11, sy), sz);
}
int fx_octaves(float o) { return (o <= 0.0) ? 3 : clamp(int(floor(o + 0.5)), 1, 5); }
float fx_fbm(float x, float y, float z, float oct)
{
    int n = fx_octaves(oct);
    float sum = 0.0, amp = 0.5, tot = 0.0;
    vec3 q = vec3(x, y, z);
    for(int o = 0; o < 5; ++o)
    {
        if(o >= n) { break; }
        sum += amp * fx_noise(q.x, q.y, q.z);
        tot += amp;
        amp *= 0.5;
        q *= 2.03;
    }
    return sum / max(tot, 1e-4);
}
float fx_ridge(float x, float y, float z, float oct)
{
    int n = min(fx_octaves(oct), 4);
    float sum = 0.0, amp = 0.5, tot = 0.0;
    vec3 q = vec3(x, y, z);
    for(int o = 0; o < 4; ++o)
    {
        if(o >= n) { break; }
        sum += amp * (1.0 - abs(fx_noise(q.x, q.y, q.z) * 2.0 - 1.0));
        tot += amp;
        amp *= 0.5;
        q *= 2.07;
    }
    return sum / max(tot, 1e-4);
}
float fx_glow(float d, float soft)
{
    float s = max(soft, 0.008);
    return clamp(exp(-(d * d) / (s * s * 0.28)) + exp(-(d * d) / (s * s * 1.20)) * 0.42, 0.0, 1.0);
}
float fx_gauss(float d, float soft) { float s = max(soft, 0.008); return exp(-(d * d) / (s * s)); }
float fx_streak(float dx, float dy, float dz, float ux, float uy, float uz, float sa, float ss)
{
    vec3 u = vec3(ux, uy, uz);
    float un = length(u);
    u = (un > 1e-4) ? u / un : vec3(0.0, 0.0, 1.0);
    vec3 dl = vec3(dx, dy, dz);
    float along = dot(dl, u);
    float side = length(dl - u * along);
    float a = max(sa, 0.010);
    float b = max(ss, 0.008);
    float head = exp(-(along * along) / (a * a * 0.45));
    float trail = exp(-(along * along) / (a * a * 2.6)) * (along <= 0.0 ? 1.0 : 0.0);
    return clamp(max(head, trail * 0.62) * exp(-(side * side) / (b * b)), 0.0, 1.0);
}
float fx_smoothstep(float e0, float e1, float x)
{
    float w = e1 - e0;
    float t = (w == 0.0) ? (x < e0 ? 0.0 : 1.0) : clamp((x - e0) / w, 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}
float fx_mix(float a, float b, float t) { return a + (b - a) * t; }
float fx_exp(float x) { return exp(clamp(x, -80.0, 80.0)); }
float fx_pow(float x, float y) { return pow(max(0.0, x), y); }
float fx_len(float x, float y, float z) { return length(vec3(x, y, z)); }
float fx_beat(float t, float s) { return pow(0.5 + 0.5 * sin(t), max(s, 0.5)); }
float fx_envelope(float p)
{
    p = clamp(p, 0.0, 1.0);
    return fx_smoothstep(0.0, 0.12, p) * (1.0 - fx_smoothstep(0.72, 1.0, p));
}
float fx_axis_x() { return u_axis.x; }
float fx_axis_y() { return u_axis.y; }
float fx_axis_z() { return u_axis.z; }
float fx_sample_axis() { return g_sample_axis; }
vec3 fx_lerp(vec3 a, vec3 b, float t)
{
    t = clamp(t, 0.0, 1.0);
    return floor(a * (1.0 - t) + b * t + 0.5);
}
vec3 fx_grad(float t)
{
    t = clamp(t, 0.0, 1.0);
    int n = max(1, u_nstops);
    if(n == 1 || t <= u_stops[0].w) { return u_stops[0].rgb; }
    if(t >= u_stops[n - 1].w) { return u_stops[n - 1].rgb; }
    for(int i = 1; i < 32; ++i)
    {
        if(i >= n) { break; }
        if(t <= u_stops[i].w)
        {
            float span = max(1e-6, u_stops[i].w - u_stops[i - 1].w);
            return fx_lerp(u_stops[i - 1].rgb, u_stops[i].rgb, (t - u_stops[i - 1].w) / span);
        }
    }
    return u_stops[n - 1].rgb;
}
float fx_paint(float t) { g_col = fx_grad(t); return 0.0; }
float fx_paint_stop(float x)
{
    int n = max(1, u_nstops);
    int idx = int(sign(x) * floor(abs(x) + 0.5));
    idx = idx - n * int(floor(float(idx) / float(n)));
    g_col = u_stops[clamp(idx, 0, n - 1)].rgb;
    return 0.0;
}
float fx_paint_mix(float t0, float t1, float k) { g_col = fx_lerp(fx_grad(t0), fx_grad(t1), k); return 0.0; }
