// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "ActionMedia.h"

#include <QImage>

#include <vector>

namespace Action
{
namespace media_gpu
{

/** Ask for the texels of `frame` at these points, the nearest ones; alpha 0 where it is see-through. */
bool Ask(const QImage& frame, const std::vector<MediaPoint>& points, EffectGpu::Output& output);

} // namespace media_gpu
} // namespace Action
