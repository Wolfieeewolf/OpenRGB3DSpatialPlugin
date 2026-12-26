// SPDX-License-Identifier: GPL-2.0-or-later

#include "TriggerRuntime.h"
#include "ActionLibrary.h"
#include "PluginLog.h"

namespace Trigger
{

void TriggerRuntime::OnEvent(const std::string& source, const std::string& event, bool active, EventEdge edge)
{
    last_error_.clear();
    const std::string key = source + "/" + event;
    if(!active)
    {
        if(source == "manual")
        {
            /* The Stop button: also what would run to its end. */
            plays_.Stop([&key](const Action::Plays::Play& play) { return play.event == key; });
        }
        else
        {
            plays_.Release(key);
        }
        return;
    }

    for(const Binding& binding : doc_.bindings)
    {
        if(!binding.enabled || binding.source != source || binding.event != event)
        {
            continue;
        }
        Action::Pack pack;
        std::string error;
        if(!Action::LoadActionById(effects_dir_, binding.pack_id, &pack, &error))
        {
            last_error_ = "Pack '" + binding.pack_id + "' failed to load: " + error;
            LOG_WARNING("[3DSpatial] Effect binding '%s': %s", binding.id.c_str(), last_error_.c_str());
            StopBinding(binding.id);
            continue;
        }
        plays_.Start(binding.id, key, std::move(pack), edge == EventEdge::Level, true);
    }
}

void TriggerRuntime::StopBinding(const std::string& binding_id)
{
    plays_.Stop([&binding_id](const Action::Plays::Play& play) { return play.id == binding_id; });
}

} // namespace Trigger
