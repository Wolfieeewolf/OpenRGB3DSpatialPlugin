// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef LIGHTSMOOTHING_H
#define LIGHTSMOOTHING_H

#include "RGBController.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

/** Eases one set of lights from what they showed last towards what they should show now. It goes by
 *  the clock, so it feels the same at every frame rate. */
class LightSmoothing
{
public:
    /** `rgb`: three numbers (0-255) for each light. `ease_ms`: how slowly they follow, 0 = at once. */
    std::vector<RGBColor> Next(const std::vector<float>& rgb, float ease_ms)
    {
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        const float passed_ms = std::max(1.0f, std::chrono::duration<float, std::milli>(now - at_).count());
        at_ = now;
        if(ease_ms <= 0.1f || shown_.size() != rgb.size())
        {
            shown_ = rgb;
        }
        else
        {
            const float step = passed_ms / (ease_ms + passed_ms);
            for(std::size_t i = 0; i < rgb.size(); ++i)
            {
                shown_[i] += step * (rgb[i] - shown_[i]);
            }
        }
        std::vector<RGBColor> colors(shown_.size() / 3u);
        for(std::size_t i = 0; i < colors.size(); ++i)
        {
            const float* const c = &shown_[i * 3u];
            colors[i] = ToRGBColor((int)std::lround(c[0]), (int)std::lround(c[1]), (int)std::lround(c[2]));
        }
        return colors;
    }

private:
    std::vector<float>                    shown_;
    std::chrono::steady_clock::time_point at_;
};

#endif
