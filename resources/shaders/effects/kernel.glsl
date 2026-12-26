// SPDX-License-Identifier: GPL-2.0-or-later
/* One pattern kernel (effects/patterns/<id>.kernel), anywhere in the room. SpatialPatternKernelShader puts the
   author's lines where it says KERNEL below. */
const float TWO_PI = 6.2831853;
float fractf(float x) { return x - floor(x); }
float hash11(float x) { return vfxHash11(x); }
float smstep(float e0, float e1, float x)
{
    float t = clamp((x - e0) / max(e1 - e0, 1e-5), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

/* How strong the pattern is at a place, 0..1. layout_id: StripPatternSurface::UnfoldMode; angle in degrees;
   repeats: how many times it fits along its way. tone: the place on the colours, 0..1. */
float kernelAt(vec3 p01, int layout_id, float angle, float repeats, float time, out float tone)
{
    vec3 l = p01 * 2.0 - 1.0;
    float turn = radians(angle);
    float s01 = p01.x;
    float t01 = p01.y;
    float u01 = p01.z;
    float way = u_shape.x;      /* how long s01 is, */
    float up = u_shape.y;       /* and t01, both like u_shape */
    bool closed = false;        /* s01 starts over without a seam */
    if(layout_id == 1)
    {
        s01 = p01.y;
        t01 = p01.x;
        way = u_shape.y;
        up = u_shape.x;
    }
    else if(layout_id == 2)
    {
        s01 = p01.z;
        u01 = p01.x;
        way = u_shape.z;
    }
    else if(layout_id == 3 || layout_id == 8)
    {
        s01 = 0.5 + 0.35 * (cos(turn) * l.x + sin(turn) * l.z);
        u01 = 0.5 + 0.35 * (cos(turn) * l.z - sin(turn) * l.x);
        way = 1.4 * max(u_shape.x, u_shape.z);
    }
    else if(layout_id == 4)
    {
        s01 = fract((atan(l.z, l.x) + turn) / TWO_PI + 1.0);
        u01 = clamp(length(l.xz) / 1.4142, 0.0, 1.0);
        way = 2.0 * (u_shape.x + u_shape.z);
        closed = true;
    }
    else if(layout_id == 5)
    {
        s01 = 0.5 + (l.x + l.y + l.z) / 6.0;
        way = length(u_shape.xyz);
    }
    else if(layout_id == 6)
    {
        s01 = (abs(l.x) + abs(l.y) + abs(l.z)) / 3.0;
        way = 0.5 * length(u_shape.xyz);
    }
    else if(layout_id == 7)
    {
        s01 = fract(0.12 * time);
        t01 = u01 = 0.5;
    }
    else if(layout_id == 9)
    {
        float off;
        way = 2.0 * (u_shape.x + u_shape.z);
        s01 = fract(vfxAlongWalls(p01, off) / way + angle / 360.0 + 1.0);
        u01 = clamp(off / (0.5 * min(u_shape.x, u_shape.z)), 0.0, 1.0);
        closed = true;
    }
    float r = max(repeats, 1.0);
    if(closed) r = floor(r + 0.5);
    /* The author's words (effects/patterns/README.md). */
    float tall = up / way;                                     /* t01 * tall measures like s01 */
    vec3 q = (p01 - 0.5) * u_shape.xyz * (r / way);            /* the place itself, turned: 1 = one repeat */
    q.xz = vec2(cos(turn) * q.x + sin(turn) * q.z, cos(turn) * q.z - sin(turn) * q.x);
    float gap = clamp(max(u_light_gap, 0.02) / way * r, 0.0, 0.45); /* between two lights, in repeats */
    float tsec = time * 0.35;
    float ph = time * 0.25;
    float u_phase = fractf(s01 * r + ph);
    float k = 0.0;                                             /* -1 dark .. 1 bright */
    tone = -1.0;                                               /* below 0: goes with the strength */
    {
KERNEL
    }
    float value = clamp(0.5 + 0.5 * k, 0.0, 1.0);
    tone = clamp(tone < 0.0 ? 0.65 * value + 0.35 * vfxLoop01(2.0 * s01) : tone, 0.0, 1.0);
    return value;
}
