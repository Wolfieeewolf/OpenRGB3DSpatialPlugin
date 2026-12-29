// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCREENCAPTURESIZE_H
#define SCREENCAPTURESIZE_H

#include <algorithm>

/** Never bigger than the screen itself. */
inline void ClampWorkingCaptureSize(int native_w, int native_h, int& width, int& height)
{
    width  = std::clamp(width, 1, std::max(native_w, 1));
    height = std::clamp(height, 1, std::max(native_h, 1));
}

#endif
