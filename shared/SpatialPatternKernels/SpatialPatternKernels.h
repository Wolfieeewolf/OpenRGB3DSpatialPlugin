// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIAL_PATTERN_KERNELS_H
#define SPATIAL_PATTERN_KERNELS_H

#include "RGBController.h"

#include <QString>
#include <string>
#include <vector>

int SpatialPatternKernelCount();
int SpatialPatternKernelClamp(int id);
/** Stable id = effects/patterns/<id>.kernel (survives reorder / display-name edits). */
const char* SpatialPatternKernelId(int kernel_id);
const char* SpatialPatternKernelDisplayName(int kernel_id);
/** The colours its author chose, dark to bright; never empty. */
std::vector<RGBColor> SpatialPatternKernelColors(int kernel_id);
/** Where the pattern with this id is now, or -1. */
int SpatialPatternKernelFindById(const std::string& id);
/** kernelAt() of kernel.glsl with this pattern in it, to go in front of a volumeMain. */
QString SpatialPatternKernelShader(int kernel_id);

#endif
