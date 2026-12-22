// SPDX-License-Identifier: GPL-2.0-or-later
// Forced into every file of a test (/FI): time stands still until the test moves it, so
// a run is the same every time and takes no real time.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
extern "C" DWORD FakeTickCount(void);
#define GetTickCount FakeTickCount
