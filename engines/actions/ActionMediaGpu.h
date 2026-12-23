// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QImage>

namespace Action
{
namespace media_gpu
{

/**
 * The texels of `frame` at UV01 pairs (interleaved u,v), nearest one. collapse_flags[i] != 0: the
 * brightest texel of that column instead. Writes RGB 0..1 and 1 where the picture is not see-through.
 * False (nothing written) while the GPU is not ready or no use.
 */
bool SampleAtUvs(const QImage& frame,
                 const float* uv01,
                 const unsigned char* collapse_flags,
                 int count,
                 float* out_rgb,
                 unsigned char* out_lit);

} // namespace media_gpu
} // namespace Action
