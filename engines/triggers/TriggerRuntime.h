// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "TriggerBinding.h"
#include "TriggerSource.h"
#include "ActionPlays.h"
#include "filesystem.h"

#include <string>

namespace Trigger
{

/** Plays the actions that are bound to an event. */
class TriggerRuntime
{
public:
    void SetEffectsDir(const filesystem::path& dir) { effects_dir_ = dir; }
    void SetDocument(Document doc) { doc_ = std::move(doc); }

    void OnEvent(const std::string& source, const std::string& event, bool active, EventEdge edge);
    void StopBinding(const std::string& binding_id);

    Action::Plays& plays() { return plays_; }
    bool IsPlaying() const { return plays_.IsPlaying(); }
    const std::string& lastError() const { return last_error_; }

private:
    filesystem::path effects_dir_;
    Document doc_;
    Action::Plays plays_;
    std::string last_error_;
};

} // namespace Trigger
