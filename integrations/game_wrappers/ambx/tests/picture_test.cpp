// SPDX-License-Identifier: GPL-2.0-or-later
// Which part of the picture lights which part of the room.
#include "../ambx_com/ambx_framezones.h"
#include "check.h"
#include <cstdio>
#include <cmath>
#include <vector>
#include <functional>
using namespace AmbxFrameZones;
struct C
{
    float r, g, b;
};
static float O[27][3];
static void Pic(std::function<C(float, float)> f, int w = 32, int h = 18)
{
    std::vector<float> v(w * h * 3);
    for(int y = 0; y < h; y++)
        for(int x = 0; x < w; x++)
        {
            C c = f((x + .5f) / w, (y + .5f) / h);
            v[(y * w + x) * 3] = c.r;
            v[(y * w + x) * 3 + 1] = c.g;
            v[(y * w + x) * 3 + 2] = c.b;
        }
    Average(v.data(), w, h, O);
}
int main()
{
    auto scene = [](float, float v) -> C { return v < .4f ? C{.2f, .4f, 1} : C{.5f, .3f, .05f}; };
    Pic(scene);
    bool a = true;
    for(int i = 0; i < 9; i++)
        a &= O[i][2] > .95f && O[18 + i][2] < .06f;
    Check("sky only up high, ground only down low", a);
    Check("middle: front has more sky than back", O[9 + 1][2] > O[9 + 7][2]);
    Pic([&](float u, float v) -> C { return v < .125f || v > .875f ? C{0, 0, 0} : scene(u, (v - .125f) / .75f); });
    bool b = true;
    for(int i = 0; i < 9; i++)
        b &= O[i][2] > .85f && O[18 + i][0] > .45f;
    Check("black bars don't darken ceiling or floor", b);
    Pic([](float, float v) -> C { return v < .4f ? C{0, 0, 0} : C{.3f, .3f, .3f}; });
    Check("night sky stays dark up high", O[1][0] < .05f && O[19][0] > .29f);
    Pic([&](float u, float v) -> C { return u < .125f || u > .875f ? C{0, 0, 0} : scene(u, v); });
    Check("4:3 side bars don't darken the sides", O[3][2] > .95f && O[5][2] > .95f);
    Pic([](float, float) -> C { return {0, 0, 0}; });
    bool d = true;
    for(auto& z : O)
        d &= z[0] == 0 && z[1] == 0;
    Check("all black stays black", d);
    Pic([](float, float) -> C { return {.4f, .2f, .1f}; });
    bool e = true;
    for(auto& z : O)
        e &= std::fabs(z[0] - .4f) < 1e-4f;
    Check("plain colour is the same everywhere", e);
    Pic([](float u, float) -> C { return u < .2f ? C{1, 0, 0} : u > .8f ? C{0, 1, 0} : C{0, 0, 0}; });
    bool g = true;
    for(int l = 0; l < 3; l++)
        g &= O[l * 9 + 3][0] > .7f && O[l * 9 + 5][1] > .7f && O[l * 9 + 3][1] == 0;
    Check("left stays left, right stays right, every height", g);
    for(int w : {1, 2, 5})
        for(int h : {1, 2, 5})
        {
            Pic([](float, float) -> C { return {.5f, .5f, .5f}; }, w, h);
            bool k = true;
            for(auto& z : O)
                k &= std::fabs(z[0] - .5f) < 1e-4f;
            if(!k)
                Check("tiny picture", false);
        }
    return Done();
}
