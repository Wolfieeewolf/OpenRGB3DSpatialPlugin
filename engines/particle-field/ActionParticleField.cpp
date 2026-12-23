// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionParticleField.h"
#include "ActionScript.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace Action
{

/** What a mode makes of the clip's pulse length p: `start + grow * p`. */
struct ParticleMode
{
    const char* name;
    const char* file;
    float count_start, count_grow;
    int   count_min, count_max;
    float reach_start, reach_grow; /* or how far they are spread */
    float soft_start, soft_grow;   /* how thick one is: fat, so that few lights still catch them */
};

static constexpr ParticleMode kModes[] = {
    {"burst",     "actions/burst.glsl",     28.0f, 56.0f, 24, 64, 0.28f, 0.55f, 0.090f, 0.10f},
    {"rain",      "actions/rain.glsl",      40.0f, 55.0f, 36, 80, 0.55f, 0.00f, 0.070f, 0.08f},
    {"fireflies", "actions/fireflies.glsl", 18.0f, 40.0f, 16, 48, 0.22f, 0.35f, 0.080f, 0.08f},
    {"meteors",   "actions/meteor.glsl",    14.0f, 34.0f, 12, 48, 0.35f, 0.40f, 0.055f, 0.07f},
    {"embers",    "actions/embers.glsl",    28.0f, 40.0f, 24, 64, 0.40f, 0.35f, 0.070f, 0.08f},
    {"swarm",     "actions/swarm.glsl",     36.0f, 48.0f, 32, 72, 0.26f, 0.38f, 0.065f, 0.07f},
};

class ParticleFieldImpl : public ActionField
{
public:
    bool Uses(const std::string& effect_id) const override
    {
        return !script::ParticlesMode(effect_id).empty();
    }

    bool PrepareForClip(const Clip& clip, int local_ms) override
    {
        const std::string name = script::ParticlesMode(script::FileId(clip));
        if(name.empty())
        {
            return false;
        }
        const ParticleMode* mode = &kModes[0];
        for(const ParticleMode& known : kModes)
        {
            if(name == known.name)
            {
                mode = &known;
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const float pulse = clip.pulse_length;
        const int   count = std::clamp((int)std::lround(mode->count_start + pulse * mode->count_grow),
                                       mode->count_min, mode->count_max);
        const float speed = std::max(0.05f, clip.speed);
        const float params[8] = {
            ClipSpanProgress(clip, local_ms),
            origin_.ox,
            origin_.oy,
            origin_.oz,
            (mode->reach_start + pulse * mode->reach_grow) * origin_.size,
            std::max(0.001f, (mode->soft_start + pulse * mode->soft_grow) * origin_.size),
            (float)count,
            speed
        };
        const float time_sec = (float)std::max(0, GpuAnimMsOr(local_ms)) * 0.001f * speed;
        return Prepare(mode->file, time_sec, params, 8);
    }
};

ActionField& ParticleField()
{
    static ParticleFieldImpl field;
    return field;
}

} // namespace Action
