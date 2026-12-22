// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Which part of the game's picture lights which part of the room: 9 compass spots
 * on 3 heights. Plain maths, no Windows, so it can be tested on its own.
 */
#ifndef OPENRGB_AMBX_FRAMEZONES_H
#define OPENRGB_AMBX_FRAMEZONES_H

#include <cmath>

namespace AmbxFrameZones
{
constexpr int kZones = 27; /* layer * 9 + spot; layer 0 top, 1 middle, 2 bottom */

/* Left and right edge per spot (0..1). Order NW N NE / W C E / SW S SE. */
constexpr float kAcross[9][2] = {
    {0.00f, 0.36f}, {0.30f, 0.70f}, {0.64f, 1.00f},
    {0.00f, 0.25f}, {0.25f, 0.75f}, {0.75f, 1.00f},
    {0.00f, 0.36f}, {0.30f, 0.70f}, {0.64f, 1.00f},
};

/* Upper and lower edge (0..1, down) per layer for the front, side and back rows. The
 * top of the picture (sky, ceiling) goes up high, the bottom (ground) down low. The
 * middle height looks further down the picture towards the back of the room, so front
 * and back still differ. */
constexpr float kDown[3][3][2] = {
    /* front          sides           back */
    {{0.00f, 0.34f}, {0.00f, 0.34f}, {0.00f, 0.34f}}, /* top */
    {{0.22f, 0.62f}, {0.30f, 0.70f}, {0.45f, 0.85f}}, /* middle */
    {{0.62f, 1.00f}, {0.66f, 1.00f}, {0.70f, 1.00f}}, /* bottom */
};

inline bool Dark(const float* p)
{
    constexpr float kBlack = 0.012f; /* about 3 of 255 */
    return p[0] < kBlack && p[1] < kBlack && p[2] < kBlack;
}

/** Black bars before and after the picture along one axis, `n` lines of `len` pixels.
 *  Only a pair of similar bars counts: a night sky or a dark floor alone is picture. */
inline void Bars(const float* rgb, int n, int len, int line_step, int px_step, int* first, int* last)
{
    *first = 0;
    *last = n;
    const auto black = [&](int line) {
        for(int i = 0; i < len; ++i)
            if(!Dark(rgb + (line * line_step + i * px_step) * 3))
                return false;
        return true;
    };
    const int most = n * 3 / 10;
    int a = 0;
    int b = 0;
    while(a <= most && black(a))
        ++a;
    while(b <= most && black(n - 1 - b))
        ++b;
    const int diff = a > b ? a - b : b - a;
    if(a > 0 && b > 0 && a <= most && b <= most && diff <= 1)
    {
        *first = a;
        *last = n - b;
    }
}

/** Average colour of each zone. `rgb` = w * h pixels, 3 floats each, top row first. */
inline void Average(const float* rgb, int w, int h, float out[kZones][3])
{
    for(int z = 0; z < kZones; ++z)
        out[z][0] = out[z][1] = out[z][2] = 0.f;
    if(!rgb || w <= 0 || h <= 0)
        return;
    int top, bottom, left, right;
    Bars(rgb, h, w, w, 1, &top, &bottom);
    Bars(rgb, w, h, 1, w, &left, &right);
    const int pw = right - left;
    const int ph = bottom - top;
    for(int layer = 0; layer < 3; ++layer)
        for(int spot = 0; spot < 9; ++spot)
        {
            const float* down = kDown[layer][spot / 3];
            const float* across = kAcross[spot];
            int x0 = left + (int)(across[0] * pw), x1 = left + (int)std::ceil(across[1] * pw);
            int y0 = top + (int)(down[0] * ph), y1 = top + (int)std::ceil(down[1] * ph);
            x1 = x1 > right ? right : (x1 <= x0 ? x0 + 1 : x1);
            y1 = y1 > bottom ? bottom : (y1 <= y0 ? y0 + 1 : y1);
            double sum[3] = {0, 0, 0};
            int n = 0;
            for(int y = y0; y < y1; ++y)
                for(int x = x0; x < x1; ++x, ++n)
                    for(int ch = 0; ch < 3; ++ch)
                        sum[ch] += rgb[(y * w + x) * 3 + ch];
            for(int ch = 0; n && ch < 3; ++ch)
                out[layer * 9 + spot][ch] = (float)(sum[ch] / n);
        }
}

} // namespace AmbxFrameZones

#endif
