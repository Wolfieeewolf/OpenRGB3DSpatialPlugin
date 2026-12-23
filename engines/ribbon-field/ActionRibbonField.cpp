// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionRibbonField.h"
#include "ActionScript.h"

#include <algorithm>
#include <string>

namespace Action
{

/** What a mode makes of the clip's pulse length p: `start + grow * p`. */
struct RibbonMode
{
    const char* name;
    const char* file;
    float reach_start, reach_grow;
    float radius_start, radius_grow, radius_min;
};

static constexpr RibbonMode kModes[] = {
    {"arc",    "actions/arc.glsl",    0.32f, 0.40f, 0.06f, 0.08f, 0.050f},
    {"helix",  "actions/helix.glsl",  0.28f, 0.35f, 0.06f, 0.08f, 0.050f},
    {"sweep",  "actions/sweep.glsl",  0.55f, 0.40f, 0.05f, 0.07f, 0.040f},
    {"cables", "actions/cables.glsl", 0.30f, 0.38f, 0.05f, 0.07f, 0.045f},
};

class RibbonFieldImpl : public ActionField
{
public:
    bool Uses(const std::string& effect_id) const override
    {
        return !script::RibbonsMode(effect_id).empty();
    }

    bool PrepareForClip(const Clip& clip, int local_ms) override
    {
        const std::string name = script::RibbonsMode(script::FileId(clip));
        if(name.empty())
        {
            return false;
        }
        const RibbonMode* mode = &kModes[0];
        for(const RibbonMode& known : kModes)
        {
            if(name == known.name)
            {
                mode = &known;
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const float pulse    = clip.pulse_length;
        const float size     = origin_.size;
        const float progress = ClipSpanProgress(clip, local_ms);
        const float params[8] = {
            progress,
            origin_.ox,
            origin_.oy,
            origin_.oz,
            (mode->reach_start + pulse * mode->reach_grow) * size,
            std::clamp(progress, 0.0f, 1.0f), /* how far a sweep is; the others run on time */
            name == "helix" ? (0.45f + pulse * 0.4f) * size /* its height */ : std::max(0.15f, clip.speed),
            std::max(mode->radius_min, (mode->radius_start + pulse * mode->radius_grow) * size)
        };
        const float time_sec = (float)std::max(0, GpuAnimMsOr(local_ms)) * 0.001f * std::max(0.05f, clip.speed);
        return Prepare(mode->file, time_sec, params, 8);
    }
};

ActionField& RibbonField()
{
    static RibbonFieldImpl field;
    return field;
}

} // namespace Action
