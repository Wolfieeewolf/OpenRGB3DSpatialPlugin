// SPDX-License-Identifier: GPL-2.0-or-later

#include "MovieSyncRuntime.h"
#include "MovieSyncCatalog.h"
#include "PluginLog.h"

namespace MovieSync
{

bool CueRuntime::Photosensitive(const std::string& effect_id) const
{
    const CatalogEffect* const look = catalog_ ? FindEffect(*catalog_, effect_id) : nullptr;
    return look && look->photosensitive;
}

void CueRuntime::OnEffect(const std::string& effect_id, const std::string& edge, bool active)
{
    problem_ = Problem::None;
    detail_.clear();
    if(!active)
    {
        /* Always honoured, for a look that is now blocked too: a held one never gets stuck on. */
        plays_.Stop([&effect_id](const Action::Plays::Play& play) { return play.event == "level" && play.id == effect_id; });
        return;
    }
    problem_ = Start(effect_id, edge == "level");
    if(problem_ == Problem::None)
    {
        plays_.Draw();
    }
}

CueRuntime::Problem CueRuntime::Start(const std::string& effect_id, bool level)
{
    if(!catalog_ || !FindEffect(*catalog_, effect_id))
    {
        LOG_WARNING("[3DSpatial] Movie Sync: unknown look '%s'", effect_id.c_str());
        return Problem::Unknown;
    }
    if(!allow_photosensitive_ && Photosensitive(effect_id))
    {
        LOG_WARNING("[3DSpatial] Movie Sync: blocked the photosensitive look '%s'", effect_id.c_str());
        return Problem::Photosensitive;
    }
    Action::Pack pack;
    if(!LoadActionForEffect(*catalog_, movie_effects_dir_, effect_id, &pack, &detail_))
    {
        LOG_WARNING("[3DSpatial] Movie Sync: %s: %s", effect_id.c_str(), detail_.c_str());
        return Problem::Broken;
    }
    plays_.Start(effect_id, level ? "level" : "pulse", std::move(pack), level, level);
    return Problem::None;
}

void CueRuntime::SetAllowPhotosensitive(bool allow)
{
    allow_photosensitive_ = allow;
    if(!allow)
    {
        plays_.Stop([this](const Action::Plays::Play& play) { return Photosensitive(play.id); });
    }
}

} // namespace MovieSync
