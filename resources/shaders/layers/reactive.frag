// SPDX-License-Identifier: GPL-2.0-or-later
/* Effect layer: Reactive waves (engines/reactive/Reactive.cpp) (see layer.glsl). u_atlas
   holds one wave per row, its values worked out by ComputeWaveFrame. */
#include "layers/bands.glsl"
float rwPrism(float dx, float dz, int sides)
{
    float r = length(vec2(dx, dz));
    if(r < 1e-8 || sides < 3) return r;
    float step = 6.28318530718 / float(sides);
    float p = mod(atan(dz, dx) + 3.14159265359, step);
    if(p < 0.0) p += step;
    p -= step * 0.5;
    return r * cos(p);
}

vec3 rwPlaneAxes(int orient, vec3 d) /* (u, v, normal) */
{
    if(orient == 0) return vec3(d.x, d.y, d.z);
    if(orient == 1) return vec3(d.x, d.z, d.y);
    return vec3(d.y, d.z, d.x);
}

/* Distances along the wave's spread (SpreadAlongDistance); unused ones repeat the first. */
vec3 rwAlong(vec3 d, int spread, int orient, int shape)
{
    vec3 a = abs(d);
    if(spread == 2) return vec3((orient == 0) ? a.x : (orient == 1) ? a.y : a.z);
    if(spread == 3) return (orient == 0) ? a.xzz : (orient == 1) ? a.xyy : a.yzz;
    if(spread == 4) return a;

    bool planar = spread == 1;
    vec2 uv = planar ? rwPlaneAxes(orient, d).xy : d.xz;
    vec2 auv = abs(uv);
    float prism = (shape >= 4 && shape <= 7) ? rwPrism(uv.x, uv.y, shape - 1) : 0.0;
    float r;
    if(planar)
    {
        if(shape == 1 || shape == 5) r = max(auv.x, auv.y);
        else if(shape == 2) r = (auv.x + auv.y) * 0.70710678;
        else r = (prism != 0.0) ? prism : length(uv);
    }
    else
    {
        if(shape == 1) r = max(a.x, max(a.y, a.z));
        else if(shape == 2) r = (a.x + a.y + a.z) * 0.57735027;
        else if(shape == 3) r = length(uv);
        else r = (prism != 0.0) ? sqrt(prism * prism + d.y * d.y) : length(d);
    }
    return vec3(r);
}

/* The strongest of up to three distances along the wave's spread. */
float rwLook(vec3 along, float radius, float sigma, int look, float core, float age, float expand)
{
    vec3 e;
    if(look == 1)
    {
        vec3 et = (along - radius) / sigma;
        vec3 front = exp(-2.0 * et * et);
        vec3 inner = 0.42 + 0.58 * clamp(along / max(radius, 1e-4), 0.0, 1.0);
        vec3 behind = inner * exp(-((radius - along) / max(expand, 1e-6)) / 0.22);
        e = max(max(front, behind * step(along, vec3(radius))), vec3(core));
    }
    else if(look == 2)
    {
        float bs = max(sigma * 1.65, sigma + 1e-5);
        vec3 et = (along - radius) / bs;
        vec3 shock = exp(-2.2 * et * et);
        vec3 fire = (1.0 - clamp(along / max(radius, 1e-4), 0.0, 1.0)) * exp(-age / 0.08);
        e = mix(shock * 0.55, max(shock, max(fire * fire * 1.25, vec3(core))), step(along, vec3(radius)));
    }
    else if(look == 3)
    {
        vec3 q = along / max(sigma * 1.8, 1e-5);
        e = max(exp(-age / 0.06) * exp(-0.5 * q * q), vec3(core));
    }
    else
    {
        vec3 e0 = (along - radius) / sigma;
        e = exp(-2.0 * e0 * e0);
        if(look == 4)
        {
            vec3 e1 = (along - max(0.0, radius - sigma * 2.8)) / sigma;
            e = max(e, exp(-2.0 * e1 * e1));
        }
    }
    return max(e.x, max(e.y, e.z));
}

/* The colour that far along a wave. band: see bands.glsl. */
vec3 waveColor(float radial01, float slot_phase, vec2 band)
{
    float turns = u_layer.hue_scroll / 360.0 + band.x;
    float cycles = u_wave_cycles * band.y;
    int pn = u_layer.palette_count;
    if(u_layer.rainbow != 0)
    {
        return rainbowHue((radial01 * cycles + slot_phase * 8.0 * 47.0 / 360.0 + turns) * 360.0);
    }
    float driver = fract(radial01 * cycles + slot_phase + turns);
    if(pn <= 0) return rainbowHue(driver * 360.0);
    /* Round the palette: the last colour melts into the first. */
    float scaled = driver * float(pn);
    int i0 = int(floor(scaled)) % pn;
    return mix(u_layer.palette[i0].rgb, u_layer.palette[(i0 + 1) % pn].rgb, fract(scaled));
}

/* The colour here; strength = how much of it the waves light. */
vec3 reactiveColor(vec3 world, out float strength)
{
    strength = 0.0;
    float e_or = 0.0;
    float wsum = 0.0;
    float along_acc = 0.0;
    float travel_acc = 0.0;
    float slot_acc = 0.0;
    int n = clamp(u_wave_count, 0, 32);
    KEEP_LOOP for(int r = 0; r < 32; ++r)
    {
        if(r >= n) break;
        vec4 a = texelFetch(u_atlas, ivec2(0, r), 0); /* origin.xyz, packed modes */
        vec4 b = texelFetch(u_atlas, ivec2(1, r), 0); /* radius, sigma, expand, gain */
        vec4 c = texelFetch(u_atlas, ivec2(2, r), 0); /* core_amp, core_sigma, age, glow_amp */
        vec4 d = texelFetch(u_atlas, ivec2(3, r), 0); /* glow_sigma, travel, slot_phase, valid */
        int modes = int(a.w + 0.5);
        int spread = modes / 1000;
        int orient = (modes / 100) % 10;
        int look = (modes / 10) % 10;
        int shape = modes % 10;
        vec3 dv = world - a.xyz;
        float dist3 = length(dv);
        vec3 along = rwAlong(dv, spread, orient, shape);
        float energy = 0.0;
        /* Lattice-safe widths: thin shells / core / glow would only hit axis points. */
        b.y = max(b.y, u_wave_min_sigma);
        c.y = max(c.y, u_wave_min_sigma);
        d.x = max(d.x, u_wave_min_sigma);
        if(b.w > 0.0)
        {
            float q = dist3 / max(c.y, 1e-5);
            float core = c.x * exp(-0.5 * q * q);
            energy = b.w * rwLook(along, b.x, b.y, look, core, c.z, b.z);
            if(spread == 1)
            {
                float off_plane = rwPlaneAxes(orient, dv).z;
                energy *= exp(-0.5 * ((off_plane * off_plane) / (b.y * b.y * 6.0)));
            }
        }
        if(c.w > 0.0)
        {
            float g = dist3 / max(d.x, 1e-4);
            float glow = c.w * exp(-0.5 * g * g);
            energy = energy + glow - energy * glow;
        }
        if(energy <= 1e-4) continue;
        e_or = e_or + energy - e_or * energy;
        wsum += energy;
        along_acc += energy * max(along.x, max(along.y, along.z));
        travel_acc += energy * d.y;
        slot_acc += energy * d.z;
    }
    if(e_or <= 0.02 || wsum <= 1e-5) return vec3(0.0);

    strength = min(1.0, e_or * clamp(u_layer.brightness, 0.0, 1.0));
    float radial01 = clamp((along_acc / wsum) / max(travel_acc / wsum, 1e-4), 0.0, 1.0);
    float slot_phase = slot_acc / wsum;
    if(!bandsOn()) return waveColor(radial01, slot_phase, vec2(0.0, 1.0));
    vec2 low, high;
    float into = bandsAt(world, low, high);
    return mix(waveColor(radial01, slot_phase, low), waveColor(radial01, slot_phase, high), into);
}

vec3 layerColor(vec3 world, vec3 p01)
{
    float strength;
    vec3 color = reactiveColor(world, strength);
    /* Pattern is the colour; the waves are the shape. */
    return (u_layer.pat_on != 0 ? patternColor(world) : color) * strength;
}
