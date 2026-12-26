// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "Action.h"
#include "gpu/EffectGpu.h"

#include <vector>

namespace Action
{

bool EvaluateMediaAtUv(const Clip& clip,
                       int local_ms,
                       float nx,
                       float ny,
                       RGBColor* out_color,
                       float* out_intensity,
                       bool collapse_v = false,
                       float uv_aspect = 1.0f);

/** Where an LED looks at a picture. */
struct MediaPoint
{
    float u = 0.5f;
    float v = 0.5f;
    float aspect = 1.0f;  /* of what the picture is spread over */
    bool  column = false; /* the brightest of the whole column at u */
};

/** How a picture is spread over a box: across its two longest sides, left to right along X where it
 *  can. In a box that is flat along the second one an LED shows its whole column. */
class MediaPlane
{
public:
    MediaPlane(float min_x, float max_x, float min_y, float max_y, float min_z, float max_z);
    MediaPoint At(float x, float y, float z) const;

private:
    float low_[3];
    float span_[3];
    float flat_;
    int   across_ = 0;
    int   up_     = 1;
};

/** On a strip an LED shows its whole column. Wide, so that a running text shows a few letters and
 *  not the whole line. */
MediaPoint MediaPointOnStrip(float axis01);

/** Ask for the picture at all these points: RGBA8, with alpha 0 where it is see-through. */
bool AskMedia(const Clip& clip, int local_ms, const std::vector<MediaPoint>& points, EffectGpu::Output& output);

/** Load the clip's picture for this moment, for EvaluateMediaAtUv and AskMedia (which see to it by
 *  themselves too). False when there is none. */
bool PrepareMediaForClip(const Clip& clip, int local_ms);

/** Read every picture again. */
void InvalidateMediaCache();

} // namespace Action
