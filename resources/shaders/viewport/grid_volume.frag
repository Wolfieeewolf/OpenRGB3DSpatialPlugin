// SPDX-License-Identifier: GPL-2.0-or-later
/* Room grid layer: an effect's volume, its slices stacked in one picture (see grid_layer.glsl). */
vec3 sampleAtlas(int n, vec3 p01)
{
    float nf = float(max(n, 2));
    float fx = clamp(p01.x, 0.0, 1.0) * (nf - 1.0);
    float fy = clamp(p01.y, 0.0, 1.0) * (nf - 1.0);
    float fz = clamp(p01.z, 0.0, 1.0) * (nf - 1.0);
    int z0 = int(floor(fz));
    int z1 = min(z0 + 1, n - 1);
    float tz = fz - float(z0);
    float u = (fx + 0.5) / nf;
    float v0 = (float(z0) * nf + fy + 0.5) / (nf * nf);
    float v1 = (float(z1) * nf + fy + 0.5) / (nf * nf);
    vec3 c0 = textureLod(u_atlas, vec2(u, v0), 0.0).rgb;
    vec3 c1 = textureLod(u_atlas, vec2(u, v1), 0.0).rgb;
    return mix(c0, c1, tz);
}

vec3 hsv2rgb(float h, float s, float v)
{
    h = fract(h);
    s = clamp(s, 0.0, 1.0);
    v = clamp(v, 0.0, 1.0);
    float hf = h * 6.0;
    int i = int(mod(floor(hf), 6.0));
    float f = hf - floor(hf);
    float p = v * (1.0 - s);
    float q = v * (1.0 - f * s);
    float t = v * (1.0 - (1.0 - f) * s);
    if(i == 0) return vec3(v, t, p);
    if(i == 1) return vec3(q, v, p);
    if(i == 2) return vec3(p, v, t);
    if(i == 3) return vec3(p, q, v);
    if(i == 4) return vec3(t, p, v);
    return vec3(v, p, q);
}

vec3 rgb2hsv(vec3 c)
{
    float cmax = max(c.r, max(c.g, c.b));
    float cmin = min(c.r, min(c.g, c.b));
    float d = cmax - cmin;
    float h = 0.0;
    if(d > 1e-5)
    {
        if(cmax == c.r) h = mod((c.g - c.b) / d, 6.0);
        else if(cmax == c.g) h = (c.b - c.r) / d + 2.0;
        else h = (c.r - c.g) / d + 4.0;
        h /= 6.0;
        if(h < 0.0) h += 1.0;
    }
    float s = (cmax <= 1e-5) ? 0.0 : d / cmax;
    return vec3(h, s, cmax);
}

vec3 applyHueSat(vec3 rgb)
{
    vec3 hsv = rgb2hsv(rgb);
    hsv.x = fract(hsv.x + u_layer.hue_shift / 360.0);
    hsv.y = clamp(hsv.y * max(u_layer.sat_mul, 0.0), 0.0, 1.0);
    return hsv2rgb(hsv.x, hsv.y, hsv.z);
}

vec3 spectralIridescent(float t01, float shade, float gloss)
{
    float t = fract(t01);
    vec3 base = rainbowHue(t * 360.0);
    vec3 lobe = rainbowHue(fract(t + 0.05) * 360.0);
    base = mix(base, lobe, 0.15);
    float lum = mix(0.42, 1.0, pow(clamp(shade, 0.0, 1.0), 0.70));
    vec3 col = base * lum;
    col = mix(col, min(base * 1.22, vec3(1.0)), clamp(gloss, 0.0, 1.0) * 0.22 * clamp(shade, 0.0, 1.0));
    return clamp(col, 0.0, 1.0);
}

vec3 litMaterial(vec3 base, float shade, float gloss)
{
    float sh = clamp(shade, 0.0, 1.0);
    float gl = clamp(gloss, 0.0, 1.0);
    /* Keep authored hue. Red stays red - only value/shade moves. */
    float lum = mix(0.38, 1.0, pow(sh, 0.72));
    vec3 body = base * lum;
    vec3 tip = min(base * mix(1.0, 1.28, gl), vec3(1.0));
    float tip_w = gl * 0.28 * sh;
    return clamp(mix(body, tip, tip_w), 0.0, 1.0);
}

/* What a finish makes of an atlas sample: colour position t, how strong it is, and where the colour
   comes from. */
struct Finish
{
    float t;
    float value;
    float lift;       /* what the colour is multiplied by */
    float gloss;
    float cut;        /* weaker than this is black */
    bool use_palette; /* else rainbow */
    bool scroll;      /* the palette scrolls too */
};

Finish readFinish(vec3 samp)
{
    /* User colours unless Rainbow is on or there are none: the choice the LED finishes make. */
    bool palette = u_layer.palette_count > 0;
    bool either = palette && u_layer.rainbow == 0;
    float gloss = clamp(samp.z, 0.0, 1.0);
    float x = samp.x;
    float x01 = clamp(x, 0.0, 1.0);
    int mode = u_layer.finish;
    if(mode == 2) return Finish(samp.y, x, x, gloss, 0.01, palette, false);
    if(mode == 3) return Finish(x, x, x, gloss, 0.01, false, true);
    if(mode == 4) return Finish(x, x, x, gloss, 0.01, true, false);
    if(mode == 5) return Finish(samp.y, x, x, gloss, 0.01, false, true);
    if(mode == 6)
    {
        /* Hue wheel. No gloss: that carved a dark seam. */
        float hue = atan(samp.y * 2.0 - 1.0, samp.x * 2.0 - 1.0) / 6.2831853;
        float v = samp.z > 0.0 ? gloss : 1.0;
        return Finish(fract(hue + 1.0), v, v, 0.0, 0.01, either, true);
    }
    if(mode == 7)
    {
        return Finish(clamp(samp.y, 0.0, 1.0), x01, clamp(0.08 + 0.92 * pow(x01, 0.88), 0.0, 1.15), gloss, 0.04, either,
                      true);
    }
    if(mode == 8) return Finish(x01, x01, pow(x01, 0.85), gloss, 0.01, either, true);
    return Finish(clamp(samp.y, 0.0, 1.0), x, x, gloss, 0.01, either, true); /* 9 */
}

vec3 applyFinish(vec3 samp)
{
    /* Plain R, G, B, like the LED path. No channel swap: it drew orange fire as blue. */
    if(u_layer.finish <= 0 || u_layer.finish > 9) return samp;
    float scroll = u_layer.hue_scroll / 360.0;
    if(u_layer.finish == 1)
    {
        /* saturation, value, hue */
        return (samp.y <= 1e-5) ? vec3(0.0) : hsv2rgb(samp.z + scroll, samp.x, samp.y);
    }
    Finish f = readFinish(samp);
    if(f.value < f.cut) return vec3(0.0);
    bool rich = u_layer.material_rich != 0;
    vec3 color;
    if(f.use_palette)
    {
        color = samplePalette(f.scroll ? fract(f.t + scroll) : f.t);
        if(rich) color = applyHueSat(color);
    }
    else
    {
        color = rich ? spectralIridescent(f.t + scroll, f.value, f.gloss) : rainbowHue((f.t + scroll) * 360.0);
    }
    return rich ? litMaterial(color, f.lift, f.gloss) : color * f.lift;
}

/* The value each finish multiplies its colour by: the shape when a pattern supplies the colour
   (same as FolderVolumeEffect::CalculateColorGrid). */
float finishValue(vec3 samp)
{
    if(u_layer.finish == 0) return clamp(max(samp.x, max(samp.y, samp.z)), 0.0, 1.0);
    if(u_layer.finish == 1) return (samp.y <= 1e-5) ? 0.0 : clamp(samp.y, 0.0, 1.0);
    Finish f = readFinish(samp);
    if(u_layer.finish == 7) return (f.value < f.cut) ? 0.0 : f.lift;
    return clamp(f.lift, 0.0, 1.0);
}

vec3 layerColor(vec3 world, vec3 p01)
{
    vec3 samp = sampleAtlas(u_layer.atlas_n, p01);
    float shade = 1.0;
    if(u_layer.depth_shade != 0)
    {
        /* FolderVolume finish_depth: radial distance (volume-local) vs median half-extent x sqrt 3. */
        vec3 he = max(u_layer.half_ext.xyz, vec3(1e-4));
        float lo = min(he.x, min(he.y, he.z));
        float hi = max(he.x, max(he.y, he.z));
        float med = he.x + he.y + he.z - lo - hi;
        float max_r = max(med, 0.2 * hi) * 1.7320508;
        vec3 local = (p01 - 0.5) * 2.0 * he;
        float nd = min(1.0, length(local) / max(max_r, 1e-3));
        shade = 0.45 + 0.55 * (1.0 - nd * 0.6);
    }
    if(u_layer.pat_on != 0)
    {
        /* Pattern is the colour; the finish's own value is the shape mask. */
        return patternColor(world) * finishValue(samp) * shade * u_layer.brightness;
    }
    return applyFinish(samp) * shade * u_layer.brightness;
}
