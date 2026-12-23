// SPDX-License-Identifier: GPL-2.0-or-later
/* From what volumeMain gives (intensity, hue, gloss...) to the colour an LED shows: one copy for the LEDs
   (effects/finish.frag) and the room grid (viewport/grid_layer.glsl). Whoever includes this first says
   where the settings are, with the FINISH_ macros. Colours are degrees of hue or a place on the palette.
   Flat: colour x intensity. Rich: shade and highlights that keep the authored hue. */
vec3 rainbowHue(float hue_deg)
{
    float hue = mod(hue_deg, 360.0);
    if(hue < 0.0) hue += 360.0;
    float c = 1.0;
    float x = c * (1.0 - abs(mod(hue / 60.0, 2.0) - 1.0));
    if(hue < 60.0) return vec3(c, x, 0.0);
    if(hue < 120.0) return vec3(x, c, 0.0);
    if(hue < 180.0) return vec3(0.0, c, x);
    if(hue < 240.0) return vec3(0.0, x, c);
    if(hue < 300.0) return vec3(x, 0.0, c);
    return vec3(c, 0.0, x);
}

vec3 samplePalette(float t)
{
    int n = clamp(FINISH_PALETTE_COUNT, 1, 8);
    float pos = clamp(t, 0.0, 1.0) * float(n - 1);
    int i0 = int(floor(pos));
    int i1 = min(i0 + 1, n - 1);
    float f = pos - float(i0);
    return mix(FINISH_PALETTE[i0].rgb, FINISH_PALETTE[i1].rgb, f);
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
    hsv.x = fract(hsv.x + FINISH_HUE_SHIFT / 360.0);
    hsv.y = clamp(hsv.y * max(FINISH_SAT_MUL, 0.0), 0.0, 1.0);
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
    bool palette = FINISH_PALETTE_COUNT > 0;
    bool either = palette && FINISH_RAINBOW == 0;
    float gloss = clamp(samp.z, 0.0, 1.0);
    float x = samp.x;
    float x01 = clamp(x, 0.0, 1.0);
    int mode = FINISH_MODE;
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
    if(FINISH_MODE <= 0 || FINISH_MODE > 9) return samp;
    float scroll = FINISH_HUE_SCROLL / 360.0;
    if(FINISH_MODE == 1)
    {
        /* saturation, value, hue */
        return (samp.y <= 1e-5) ? vec3(0.0) : hsv2rgb(samp.z + scroll, samp.x, samp.y);
    }
    Finish f = readFinish(samp);
    if(f.value < f.cut) return vec3(0.0);
    bool rich = FINISH_RICH != 0;
    vec3 color;
    if(f.use_palette)
    {
        /* Scrolling walks to the palette's last colour and back: starting over at the first one was a jump. */
        color = samplePalette(f.scroll ? 1.0 - abs(mod(f.t + 2.0 * scroll, 2.0) - 1.0) : f.t);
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
    if(FINISH_MODE == 0) return clamp(max(samp.x, max(samp.y, samp.z)), 0.0, 1.0);
    if(FINISH_MODE == 1) return (samp.y <= 1e-5) ? 0.0 : clamp(samp.y, 0.0, 1.0);
    Finish f = readFinish(samp);
    if(FINISH_MODE == 7) return (f.value < f.cut) ? 0.0 : f.lift;
    return clamp(f.lift, 0.0, 1.0);
}
