// SPDX-License-Identifier: GPL-2.0-or-later
/* Effect layer: Screen Mirror (engines/screen-mirror/ScreenMirror_Render.cpp) (see layer.glsl). */

/* Which spot of screen k a place shows: the outside of a ball around the screen's centre. Its local -z
   side gets the middle of the picture and the +z side the edges, so the picture seems to go on
   outwards into the room. */
vec2 smMapToScreen(int k, vec3 world)
{
    vec3 local = ((world - u_screen[k].pos.xyz) * mat3(u_screen[k].rot[0].xyz, u_screen[k].rot[1].xyz, u_screen[k].rot[2].xyz)) * u_screen[k].inv_scale.xyz;
    float hw = max(u_screen[k].half_size.x, 1e-4);
    float hh = max(u_screen[k].half_size.y, 1e-4);
    vec3 nn = local / vec3(hw, hh, max(hw, hh));
    float len = length(nn);
    if(len < 1e-6) return vec2(0.5);
    vec3 p = nn / len;
    float tz = p.z - 1.0;
    float denom = p.x * p.x + p.y * p.y + tz * tz;
    if(denom < 1e-8) return vec2(0.5);
    float m = 2.0 * sqrt(denom);
    return clamp(vec2(0.5 + p.x / m, 0.5 + p.y / m), 0.0, 1.0);
}

bool smInZones(int k, vec2 uv)
{
    int n = u_screen[k].zone_count;
    if(n <= 0) return true;
    KEEP_LOOP for(int z = 0; z < 64; ++z)
    {
        if(z >= n) break;
        vec4 zone = u_screen[k].zones[z];
        if(uv.x >= zone.x && uv.x <= zone.y && uv.y >= zone.z && uv.y <= zone.w) return true;
    }
    return false;
}

float smFalloff(int k, float dist_mm)
{
    float max_mm = u_screen[k].max_mm;
    float coverage = max(u_screen[k].coverage, 0.0);
    float softness = u_screen[k].softness;
    float curve = clamp(u_screen[k].curve, 0.25, 4.0);
    bool inverted = u_screen[k].inverted != 0;
    if(coverage <= 0.0001 || max_mm <= 0.0) return 0.0;
    if(inverted)
    {
        float range = max(max_mm * coverage, 10.0);
        if(dist_mm >= range) return 0.0;
        float nd = pow(clamp(dist_mm / range, 0.0, 1.0), curve);
        float plateau = clamp(softness / 100.0, 0.0, 0.95);
        if(nd <= plateau) return 1.0;
        float t = clamp((nd - plateau) / max(1.0 - plateau, 1e-4), 0.0, 1.0);
        t = t * t * (3.0 - 2.0 * t);
        return 1.0 - t;
    }
    if(coverage >= 0.999) return 1.0;
    float nd = pow(clamp(dist_mm / max(max_mm, 1.0), 0.0, 1.0), curve);
    float boundary = max(0.0, 1.0 - coverage);
    if(boundary <= 0.0005) return 1.0;
    float feather = clamp(softness / 100.0, 0.0, 0.95) * 0.5;
    float fade_start = max(0.0, boundary - feather);
    float t = clamp((nd - fade_start) / max(boundary - fade_start, 1e-5), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

vec3 smGrade(int k, vec3 c) /* 0..255 */
{
    float brightness = u_screen[k].brightness;
    float threshold = u_screen[k].threshold;
    float wr_max = max(u_screen[k].white_rolloff_max, 1.0);
    if(threshold > 0.0)
    {
        float thr = min(255.0, threshold);
        float lum0 = dot(c, vec3(0.299, 0.587, 0.114));
        float level = max(lum0, max(c.r, max(c.g, c.b)));
        if(level <= thr)
        {
            float t = (thr <= 0.0) ? 1.0 : max(0.0, level / thr);
            c *= t * t;
        }
    }
    float lum = dot(c, vec3(0.299, 0.587, 0.114));
    float mx = max(c.r, max(c.g, c.b));
    float mn = min(c.r, min(c.g, c.b));
    float sat = (mx > 0.001) ? ((mx - mn) / mx) : 0.0;
    float wr_full = clamp(u_screen[k].white_rolloff, 0.0, wr_max);
    float wr_sub = min(1.0, wr_full);
    if(lum > 242.0 && sat < 0.20)
    {
        float t = clamp((lum - 242.0) / 13.0, 0.0, 1.0) * (1.0 - wr_sub);
        c = mix(c, vec3(lum), t);
    }
    if(wr_sub > 0.0)
    {
        c -= vec3(wr_sub * min(c.r, min(c.g, c.b)));
    }
    float ultra = (wr_max > 1.0) ? clamp((wr_full - 1.0) / (wr_max - 1.0), 0.0, 1.0) : 0.0;
    if(ultra > 0.0)
    {
        float gray = (c.r + c.g + c.b) / 3.0;
        c = clamp(vec3(gray) + (c - vec3(gray)) * (1.0 + ultra * 0.95), 0.0, 255.0);
    }
    c *= brightness;
    float vib = clamp(u_screen[k].vibrance, 0.0, 2.0);
    if(abs(vib - 1.0) > 0.001)
    {
        float gray = (c.r + c.g + c.b) / 3.0;
        c = clamp(vec3(gray) + (c - vec3(gray)) * vib, 0.0, 255.0);
    }
    return clamp(c * u_screen[k].gain.xyz, 0.0, 255.0);
}

vec3 smFetch(int k, vec2 uv) /* nearest pixel; 0..255 */
{
    int w = max(u_screen[k].frame_w, 1);
    int h = max(u_screen[k].frame_h, 1);
    int row0 = u_screen[k].row0;
    float u = clamp(uv.x, 0.0, 1.0);
    float v = clamp(1.0 - uv.y, 0.0, 1.0);
    ivec2 px = ivec2(clamp(int(u * float(w - 1) + 0.5), 0, w - 1),
                     row0 + clamp(int(v * float(h - 1) + 0.5), 0, h - 1));
    return texelFetch(u_atlas, px, 0).rgb * 255.0;
}

vec3 layerColor(vec3 world, vec3 p01)
{
    vec3 acc = vec3(0.0);
    float acc_w = 0.0;
    int n = clamp(u_screen_count, 0, 4);
    KEEP_LOOP for(int k = 0; k < 4; ++k)
    {
        if(k >= n) break;
        vec2 uv = smMapToScreen(k, world);
        if(!smInZones(k, uv)) continue;
        uv.x = clamp(uv.x, u_screen[k].crop.x, u_screen[k].crop.y);
        uv.y = clamp(uv.y, u_screen[k].crop.z, u_screen[k].crop.w);
        float dist_mm = length(world - u_screen[k].pos.xyz) * u_grid_scale_mm;
        float wgt = smFalloff(k, dist_mm);
        if(wgt <= 0.01) continue;
        acc += wgt * smGrade(k, smFetch(k, uv));
        acc_w += wgt;
    }
    g_alpha = min(acc_w, 1.0); /* the lights' screens come one by one and are mixed by weight */
    if(acc_w <= 0.01) return vec3(0.0);
    return clamp(acc / acc_w, 0.0, 255.0) / 255.0 * u_layer.brightness;
}
