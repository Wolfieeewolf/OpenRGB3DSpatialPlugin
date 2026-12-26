// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SPATIAL_PATTERN_KERNELS_H
#define SPATIAL_PATTERN_KERNELS_H

#include <QString>
#include <string>

int SpatialPatternKernelCount();
int SpatialPatternKernelClamp(int id);
/** Stable id = effects/patterns/<id>.kernel (survives reorder / display-name edits). */
const char* SpatialPatternKernelId(int kernel_id);
const char* SpatialPatternKernelDisplayName(int kernel_id);
const char* SpatialPatternKernelPaletteName(int kernel_id);
/** Where the pattern with this id is now, or -1. */
int SpatialPatternKernelFindById(const std::string& id);
QString SpatialPatternKernelShader();

#endif
