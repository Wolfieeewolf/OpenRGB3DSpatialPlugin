// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCREENCAPTURESIZE_H
#define SCREENCAPTURESIZE_H

#include <algorithm>

/** Capture quality of Screen Mirror: 0 (320 x 180) up to this (1920 x 1080). Lights can't show more. */
inline constexpr int kScreenMirrorQualityMax = 5;

inline int ScreenMirrorClampQuality(int quality)
{
    return std::clamp(quality, 0, kScreenMirrorQualityMax);
}

inline void ScreenMirrorQualityToSize(int quality, int& width, int& height)
{
    static constexpr int kSizes[kScreenMirrorQualityMax + 1][2] = {
        {320, 180}, {480, 270}, {640, 360}, {960, 540}, {1280, 720}, {1920, 1080}};
    const int* const size = kSizes[ScreenMirrorClampQuality(quality)];
    width  = size[0];
    height = size[1];
}

/** Never bigger than the screen itself. */
inline void ClampWorkingCaptureSize(int native_w, int native_h, int& width, int& height)
{
    width  = std::clamp(width, 1, std::max(native_w, 1));
    height = std::clamp(height, 1, std::max(native_h, 1));
}

#endif
