// SPDX-License-Identifier: GPL-2.0-or-later
// Which wind and rumble reaches a fan or rumbler, by where it stands.
// c++ -std=c++17 engines/game/tests/haptics_test.cpp -o haptics_test && ./haptics_test
#include "../Game/AmbxHapticsOutput.h"
#include "check.h"

#include <array>
#include <cstdio>
#include <cstdlib>
using namespace AmbxHapticsOutput;
using A = std::array<float, 9>;
static int old(const A& v, const int (&s)[3])
{
    static const int C[3] = {1, 4, 7};
    float l = 0;
    int b = -1;
    for(int k = 0; k < 6; ++k)
    {
        int i = k < 3 ? s[k] : C[k - 3];
        if(v[i] > l)
        {
            l = v[i];
            b = i;
        }
    }
    return b;
}
int main()
{
    const int L[3] = {0, 3, 6}, R[3] = {2, 5, 8};
    int d = 0;
    for(int n = 0; n < 300000; n++)
    {
        A v;
        for(float& x : v)
            x = (rand() % 5) * .25f;
        d += old(v, L) != StrongestCell(v, 3, kRumbleReach);
        d += old(v, R) != StrongestCell(v, 5, kRumbleReach);
    }
    Check("rumblers at W and E: each side plus the middle column", d == 0);
    auto one = [](int c)
    {
        A v{};
        v[c] = 1;
        return v;
    };
    bool any = true, off = true;
    for(int c = 0; c < 9; c++)
    {
        any &= StrongestCell(one(c), 9, 1) == c && StrongestCell(one(c), 4, 1) == c;
        off &= StrongestCell(one(c), -1, 2) < 0;
    }
    Check("anywhere / centre take all", any);
    Check("off takes nothing", off);
    bool sym = true;
    for(int c = 0; c < 9; c++)
        for(int s = 0; s < 9; s++)
            if(c != 4 && s != 4)
                sym &= CellNear(c, s, 1) == CellNear(s, c, 1);
    Check("reach is even both ways", sym);
    return Done();
}
