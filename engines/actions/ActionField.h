// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "Action.h"
#include "LEDPosition3D.h"
#include "gpu/EffectGpu.h"

#include <QByteArray>

#include <vector>

/**
 * Clips that a shader draws: the effect's `.fx` says `shader: name`, and name.fs beside it has a volumeMain (see
 * clip.glsl), and a particleMain when things fly about. Everything moves through the whole room; each light shows
 * what is where it hangs. Without the GPU they stay dark.
 */
namespace Action::field
{
/** The effect draws with a shader. */
bool Uses(const std::string& effect_id);

/** The box a clip fills. */
struct Box
{
    Vector3D size{1, 1, 1}; /* how long it is each way */
    Vector3D low{0, 0, 0};  /* the room in it, 0..1: with its centre off the middle, a clip's box is bigger */
    Vector3D high{1, 1, 1};
};

/** Where a clip is seen. */
struct Points
{
    std::vector<float> xyz;        /* 0..1 in the box, three for each point */
    std::size_t        lights = 0; /* the first ones are lights, so the effect can go there; the rest is air */
    Box                box;
};

/** False while its shader still compiles, or can't be used. */
bool Prepare(const std::string& effect_id);
/** The clip at every point, for `output` to Take and Colour. `outside` (may be null) gets a 1 for each point that
 *  the clip doesn't reach: they show its edge. */
bool Ask(const Clip& clip, int local_ms, const Points& points, EffectGpu::Output& output,
         std::vector<unsigned char>* outside = nullptr);
/** From what the shader gives (light, place on the colours, how white hot) to RGBA8 in the clip's colours. */
void Colour(const Clip& clip, QByteArray* texels);

/** The clip's centre and size in its box, for the next Ask. */
void SetOrigin(const ClipOrigin01& origin);
/** The Action toolbox: `.fx` files with the `.fs` files beside them. Forgets every shader. */
void SetToolbox(const filesystem::path& dir);
} // namespace Action::field
