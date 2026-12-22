// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdio>

inline int g_fails = 0;

inline void Check(const char* what, bool ok)
{
    g_fails += !ok;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

inline int Done()
{
    std::printf("fails %d\n", g_fails);
    return g_fails ? 1 : 0;
}
