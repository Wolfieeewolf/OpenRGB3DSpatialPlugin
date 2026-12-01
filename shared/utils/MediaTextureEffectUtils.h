// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MEDIATEXTUREEFFECTUTILS_H
#define MEDIATEXTUREEFFECTUTILS_H

#include "RGBController.h"

#include <QImage>
#include <QRgb>

#include <algorithm>
#include <cmath>

namespace MediaTextureEffect
{
inline float Frac01(float x)
{
    return x - std::floor(x);
}

inline RGBColor LerpRGB(RGBColor a, RGBColor b, float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    const int r = (int)(RGBGetRValue(a) * (1.0f - t) + RGBGetRValue(b) * t + 0.5f);
    const int g = (int)(RGBGetGValue(a) * (1.0f - t) + RGBGetGValue(b) * t + 0.5f);
    const int bl = (int)(RGBGetBValue(a) * (1.0f - t) + RGBGetBValue(b) * t + 0.5f);
    return ToRGBColor(std::min(255, r), std::min(255, g), std::min(255, bl));
}

}

#endif
