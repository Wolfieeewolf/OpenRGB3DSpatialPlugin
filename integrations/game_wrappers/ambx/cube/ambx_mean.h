// SPDX-License-Identifier: GPL-2.0-or-later
// Shared screen mean-color → 9×3 ColorRef grid (soft capture + FXGen hooks).

#ifndef OPENRGB_AMBX_MEAN_H
#define OPENRGB_AMBX_MEAN_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>

namespace AmbxMean
{

/**
 * Sample a window client area (or the virtual desktop when `desktop`) into a
 * 9×3 ColorRef grid matching AmbxCube layout. Returns false if grab fails.
 */
bool SampleToGrid(HWND hwnd, bool desktop, std::uint32_t* grid27);

/** Sample + AmbxCube::EmitGrid. Foreground window when hwnd is null and !desktop. */
bool EmitMeanColor(HWND hwnd, bool desktop);

} // namespace AmbxMean

#endif
