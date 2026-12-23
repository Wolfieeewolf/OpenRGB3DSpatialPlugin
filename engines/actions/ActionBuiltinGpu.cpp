// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionBuiltinGpu.h"
#include "ActionScript.h"

#include <string>

namespace Action
{

/** The shader of an effect that needs no file in the toolbox, or null. */
static const char* FileFor(const std::string& id)
{
    if(id == "plasma")
    {
        return "actions/plasma.glsl";
    }
    if(id == "fire")
    {
        return "actions/fire.glsl";
    }
    if(id == "snow")
    {
        return "actions/snow.glsl";
    }
    return id == "colorwash" ? "actions/colorwash.glsl" : nullptr;
}

class BuiltinFieldImpl : public ActionField
{
public:
    bool Uses(const std::string& effect_id) const override
    {
        return FileFor(effect_id) != nullptr && !script::UsesField(effect_id);
    }

    bool PrepareForClip(const Clip& clip, int local_ms) override
    {
        const std::string id = script::FileId(clip);
        if(!Uses(id))
        {
            return false;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        float params[6];
        const float time_sec = ClipParams(clip, local_ms, 0.05f, params);
        return Prepare(FileFor(id), time_sec, params, 6);
    }
};

ActionField& BuiltinField()
{
    static BuiltinFieldImpl field;
    return field;
}

} // namespace Action
