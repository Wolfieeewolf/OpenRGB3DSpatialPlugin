// SPDX-License-Identifier: GPL-2.0-or-later

#include "SpatialPatternPalettes.h"
#include "SpatialPatternKernels.h"
#include <algorithm>
#include <cmath>
#include <string>

static RGBColor PackBGR(unsigned char r, unsigned char g, unsigned char b)
{
    return (RGBColor)((b << 16) | (g << 8) | r);
}

static RGBColor HsvToBgr(float h_deg, float s, float v)
{
    h_deg = std::fmod(h_deg, 360.0f);
    if(h_deg < 0.0f)
    {
        h_deg += 360.0f;
    }
    s = std::clamp(s, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);
    float c = v * s;
    float x = c * (1.0f - std::fabs(std::fmod(h_deg / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float rp = 0, gp = 0, bp = 0;
    if(h_deg < 60.0f)
    {
        rp = c;
        gp = x;
    }
    else if(h_deg < 120.0f)
    {
        rp = x;
        gp = c;
    }
    else if(h_deg < 180.0f)
    {
        gp = c;
        bp = x;
    }
    else if(h_deg < 240.0f)
    {
        gp = x;
        bp = c;
    }
    else if(h_deg < 300.0f)
    {
        rp = x;
        bp = c;
    }
    else
    {
        rp = c;
        bp = x;
    }
    return PackBGR((unsigned char)(255.0f * (rp + m)),
                   (unsigned char)(255.0f * (gp + m)),
                   (unsigned char)(255.0f * (bp + m)));
}

static RGBColor LerpBGR(RGBColor a, RGBColor b, float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    unsigned char ra = (unsigned char)(a & 0xFF), ga = (unsigned char)((a >> 8) & 0xFF), ba = (unsigned char)((a >> 16) & 0xFF);
    unsigned char rb = (unsigned char)(b & 0xFF), gb = (unsigned char)((b >> 8) & 0xFF), bb = (unsigned char)((b >> 16) & 0xFF);
    auto l = [t](unsigned char u, unsigned char v) -> unsigned char {
        return (unsigned char)(u + (float)(v - u) * t);
    };
    return PackBGR(l(ra, rb), l(ga, gb), l(ba, bb));
}

static float Hash01(float x)
{
    float f = std::sin(x * 12.9898f) * 43758.547f;
    return f - std::floor(f);
}

static RGBColor TonePairByKernel(int kernel_id, float p01)
{
    static const RGBColor kPairs[][2] = {
        {PackBGR(24, 120, 220), PackBGR(180, 230, 255)},
        {PackBGR(80, 30, 160), PackBGR(220, 140, 255)},
        {PackBGR(0, 130, 110), PackBGR(140, 230, 180)},
        {PackBGR(180, 70, 20), PackBGR(255, 210, 120)},
        {PackBGR(140, 20, 70), PackBGR(255, 150, 200)},
        {PackBGR(40, 90, 170), PackBGR(180, 200, 255)},
    };
    constexpr int kCount = (int)(sizeof(kPairs) / sizeof(kPairs[0]));
    int idx = SpatialPatternKernelClamp(kernel_id) % kCount;
    return LerpBGR(kPairs[idx][0], kPairs[idx][1], p01);
}

RGBColor SampleKernelPatternPalette(int kernel_id, float p01, float time_sec)
{
    p01 = std::fmod(p01, 1.0f);
    if(p01 < 0.0f)
    {
        p01 += 1.0f;
    }
    const std::string palette = SpatialPatternKernelPaletteName(kernel_id);

    if(palette == "fire")
    {
        RGBColor black = PackBGR(0, 0, 0);
        RGBColor red = PackBGR(255, 18, 0);
        RGBColor orange = PackBGR(255, 110, 8);
        RGBColor yellow = PackBGR(255, 210, 36);
        RGBColor white = PackBGR(255, 248, 210);
        if(p01 < 0.18f)
        {
            return LerpBGR(black, red, p01 / 0.18f);
        }
        if(p01 < 0.42f)
        {
            return LerpBGR(red, orange, (p01 - 0.18f) / 0.24f);
        }
        if(p01 < 0.72f)
        {
            return LerpBGR(orange, yellow, (p01 - 0.42f) / 0.30f);
        }
        return LerpBGR(yellow, white, (p01 - 0.72f) / 0.28f);
    }
    if(palette == "ocean")
    {
        RGBColor deep = PackBGR(4, 28, 96);
        RGBColor mid = PackBGR(20, 130, 190);
        RGBColor foam = PackBGR(200, 240, 255);
        if(p01 < 0.48f)
        {
            return LerpBGR(deep, mid, p01 / 0.48f);
        }
        return LerpBGR(mid, foam, (p01 - 0.48f) / 0.52f);
    }
    if(palette == "matrix")
    {
        float g = 40.0f + 215.0f * p01;
        return PackBGR((unsigned char)(g * 0.15f), (unsigned char)g, (unsigned char)(g * 0.25f));
    }
    if(palette == "halloween")
    {
        return LerpBGR(PackBGR(255, 80, 0), PackBGR(140, 0, 200), 0.35f + 0.65f * p01);
    }
    if(palette == "cylon")
    {
        return LerpBGR(PackBGR(18, 0, 0), PackBGR(255, 28, 8), std::pow(p01, 1.85f));
    }
    if(palette == "candle")
    {
        return LerpBGR(PackBGR(255, 100, 28), PackBGR(255, 236, 170), std::pow(p01, 0.9f));
    }
    if(palette == "meteor")
    {
        return LerpBGR(PackBGR(255, 220, 110), PackBGR(28, 12, 70), std::pow(1.0f - p01, 0.85f));
    }
    if(palette == "frequency")
    {
        return HsvToBgr(p01 * 200.0f + time_sec * 18.0f, 0.78f, 0.9f);
    }
    if(palette == "distortion")
    {
        return HsvToBgr(p01 * 280.0f + time_sec * 10.0f, 0.7f, 0.88f);
    }
    if(palette == "lissajous")
    {
        return LerpBGR(PackBGR(40, 180, 255), PackBGR(255, 80, 200), p01);
    }
    if(palette == "blackhole")
    {
        return LerpBGR(PackBGR(10, 0, 30), PackBGR(180, 120, 255), std::pow(p01, 1.4f));
    }
    if(palette == "sin3")
    {
        return HsvToBgr(p01 * 160.0f + time_sec * 12.0f, 0.65f, 0.92f);
    }
    if(palette == "sparkle")
    {
        float hue = std::fmod(p01 * 220.0f + Hash01(p01 * 17.3f + time_sec) * 45.0f, 360.0f);
        return HsvToBgr(hue, 0.65f, 0.25f + 0.7f * p01);
    }
    if(palette == "tricolor")
    {
        float u = p01 * 3.0f;
        int band = (int)std::floor(u) % 3;
        float f = u - std::floor(u);
        RGBColor c0 = PackBGR(255, 0, 0);
        RGBColor c1 = PackBGR(0, 255, 0);
        RGBColor c2 = PackBGR(0, 0, 255);
        if(band == 0)
        {
            return LerpBGR(c0, c1, f);
        }
        if(band == 1)
        {
            return LerpBGR(c1, c2, f);
        }
        return LerpBGR(c2, c0, f);
    }
    if(palette == "trifade")
    {
        float u = p01 * 3.0f;
        int band = (int)std::floor(u) % 3;
        float f = u - std::floor(u);
        RGBColor a = PackBGR(255, 0, 120);
        RGBColor b = PackBGR(0, 200, 255);
        RGBColor c = PackBGR(255, 220, 0);
        if(band == 0)
        {
            return LerpBGR(a, b, f);
        }
        if(band == 1)
        {
            return LerpBGR(b, c, f);
        }
        return LerpBGR(c, a, f);
    }
    if(palette == "chase")
    {
        return LerpBGR(PackBGR(0, 0, 0), PackBGR(255, 255, 255), (std::sin(p01 * 6.2831853f) * 0.5f + 0.5f));
    }
    if(palette == "spectrum")
    {
        return HsvToBgr(p01 * 240.0f + time_sec * 14.0f, 0.72f, 0.92f);
    }
    if(palette == "bounce")
    {
        RGBColor deep = PackBGR(160, 30, 120);
        RGBColor hot  = PackBGR(255, 140, 230);
        return LerpBGR(deep, hot, std::pow(p01, 0.85f));
    }
    if(palette == "bpm")
    {
        return LerpBGR(PackBGR(80, 0, 120), PackBGR(255, 220, 60), p01);
    }
    return TonePairByKernel(kernel_id, p01);
}
