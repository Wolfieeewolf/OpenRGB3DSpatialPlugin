// SPDX-License-Identifier: GPL-2.0-or-later
/* From what volumeMain gives (intensity, hue, gloss...) to the colour a light shows. Colours are degrees of
   hue or a place on the palette. Flat: the plain colour wherever there is light. Rich: shade and highlights that keep the
   authored hue. */
vec3 rainbowHue(float hue_deg)
{
    float hue = mod(hue_deg, 360.0);
    float x = 1.0 - abs(mod(hue / 60.0, 2.0) - 1.0);
    if(hue < 60.0) return vec3(1.0, x, 0.0);
    if(hue < 120.0) return vec3(x, 1.0, 0.0);
    if(hue < 180.0) return vec3(0.0, 1.0, x);
    if(hue < 240.0) return vec3(0.0, x, 1.0);
    if(hue < 300.0) return vec3(x, 0.0, 1.0);
    return vec3(1.0, 0.0, x);
}

/* Place t on `count` colours, the first of them at `first`. */
vec3 paletteColor(int first, int count, float t)
{
    int n = clamp(count, 1, 8);
    float pos = clamp(t, 0.0, 1.0) * float(n - 1);
    int i0 = int(floor(pos));
    int i1 = min(i0 + 1, n - 1);
    return mix(u_layer.palette[first + i0].rgb, u_layer.palette[first + i1].rgb, pos - float(i0));
}
vec3 samplePalette(float t) { return paletteColor(0, u_layer.palette_count, t); }
/* Once round all the colours, from the last on to the first. */
vec3 wheelColor(float t)
{
    int n = clamp(u_layer.palette_count, 1, 8);
    float pos = fract(t) * float(n);
    int i0 = min(int(floor(pos)), n - 1);
    return mix(u_layer.palette[i0].rgb, u_layer.palette[(i0 + 1) % n].rgb, pos - float(i0));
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
    }
    float s = (cmax <= 1e-5) ? 0.0 : d / cmax;
    return vec3(h, s, cmax);
}

vec3 applyHueSat(vec3 rgb)
{
    if(u_layer.hue_shift == 0.0 && u_layer.sat_mul == 1.0) return rgb;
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
    /* A glow has to fade out: without this its faint edge stayed at a third of full and then went black at once. */
    lum *= smoothstep(0.0, 0.25, sh);
    vec3 body = base * lum;
    vec3 tip = min(base * mix(1.0, 1.28, gl), vec3(1.0));
    float tip_w = gl * 0.28 * sh;
    return clamp(mix(body, tip, tip_w), 0.0, 1.0);
}

/* What a finish makes of what the look gives: colour position t, how strong it is, and where the colour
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
    /* User colours unless Rainbow is on or there are none. */
    bool palette = u_layer.palette_count > 0;
    bool either = palette && u_layer.rainbow == 0;
    float gloss = clamp(samp.z, 0.0, 1.0);
    float x = samp.x;
    float x01 = clamp(x, 0.0, 1.0);
    int mode = u_layer.finish;
    if(mode == 2) return Finish(samp.y, x, x, gloss, 0.01, either, false);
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
    if(mode == 9) return Finish(clamp(samp.y, 0.0, 1.0), x01, x01, gloss, 0.002, either, true);
    return Finish(clamp(samp.y, 0.0, 1.0), x, x, gloss, 0.01, either, true); /* 8 */
}

/* 0..1 and back again: starting over at the first colour of a palette would be a jump. */
float thereAndBack(float t)
{
    return 1.0 - abs(mod(t, 2.0) - 1.0);
}

/* Flat: one brightness for all of a shape, only its edge is soft. */
float flatLight(float light)
{
    return smoothstep(0.08, 0.45, light);
}

vec3 finishColor(Finish f)
{
    if(f.value < f.cut) return vec3(0.0);
    float scroll = u_layer.hue_scroll / 360.0;
    bool rich = u_layer.material_rich != 0;
    vec3 color;
    if(f.use_palette)
    {
        if(u_layer.finish == 6) color = wheelColor(f.t + scroll);
        else color = samplePalette(f.scroll ? thereAndBack(f.t + 2.0 * scroll) : f.t);
    }
    else
    {
        /* Light mostly lies in the middle of its colours: twice round, so that every hue is there. */
        float hue = u_layer.finish == 9 ? 2.0 * f.t : f.t;
        color = (rich && u_layer.finish != 9) ? spectralIridescent(f.t + scroll, f.value, f.gloss) : rainbowHue((hue + scroll) * 360.0);
    }
    color = applyHueSat(color);
    if(!rich) return color * flatLight(f.lift);
    if(u_layer.finish == 9) return mix(color, vec3(1.0), f.gloss) * f.lift;
    return litMaterial(color, f.lift, f.gloss);
}

/* The value each finish multiplies its colour by: the shape, when a pattern supplies the colour. */
float finishValue(vec3 samp)
{
    float light = max(samp.x, max(samp.y, samp.z));
    if(u_layer.finish != 0)
    {
        Finish f = readFinish(samp);
        light = (u_layer.finish == 7 && f.value < f.cut) ? 0.0 : f.lift;
    }
    return u_layer.material_rich != 0 ? clamp(light, 0.0, 1.0) : flatLight(light);
}
