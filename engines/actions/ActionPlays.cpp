// SPDX-License-Identifier: GPL-2.0-or-later

#include "ActionPlays.h"

#include <algorithm>

namespace Action
{

void Plays::SetCallbacks(PrepareFn prepare, ApplyFn apply)
{
    prepare_ = std::move(prepare);
    apply_ = std::move(apply);
}

void Plays::Start(const std::string& id, const std::string& event, Pack pack, bool lasting, bool again)
{
    if(!lasting && pack.loop == LoopMode::WhileActive)
    {
        pack.loop = LoopMode::Once;
    }
    const bool first = plays_.empty();
    if(again)
    {
        Stop([&id](const Play& play) { return play.id == id; });
    }
    Play play;
    play.id = id;
    play.event = event;
    play.player.SetPack(pack);
    play.player.Play();
    plays_.push_back(std::move(play));
    if(first && prepare_)
    {
        prepare_();
    }
}

void Plays::Stop(const std::function<bool(const Play&)>& which)
{
    plays_.erase(std::remove_if(plays_.begin(), plays_.end(), which), plays_.end());
}

void Plays::Release(const std::string& event)
{
    Stop([&event](const Play& play) {
        return play.event == event && play.player.GetPack().loop == LoopMode::WhileActive;
    });
    for(Play& play : plays_)
    {
        play.active = play.active && play.event != event;
    }
}

bool Plays::Tick(int dt_ms)
{
    plays_.erase(std::remove_if(plays_.begin(), plays_.end(),
                                [dt_ms](Play& play) { return !play.player.Tick(dt_ms, play.active); }),
                 plays_.end());
    Draw();
    return !plays_.empty();
}

void Plays::Draw()
{
    if(!apply_ || plays_.empty())
    {
        return;
    }
    std::vector<const Play*> ordered;
    ordered.reserve(plays_.size());
    for(const Play& play : plays_)
    {
        ordered.push_back(&play);
    }
    std::stable_sort(ordered.begin(), ordered.end(), [](const Play* a, const Play* b) {
        return a->player.GetPack().priority < b->player.GetPack().priority;
    });
    BeginCompositeFrame();
    for(const Play* play : ordered)
    {
        SetGpuAnimMs(play->player.ElapsedMs()); /* does not start again with each round of a loop */
        apply_(play->player.GetPack(), play->player.LocalMs());
        SetGpuAnimMs(-1);
    }
    EndCompositeFrame();
}

} // namespace Action
