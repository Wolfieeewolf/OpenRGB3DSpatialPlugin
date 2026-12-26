// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "ActionPlayer.h"

#include <functional>
#include <string>
#include <vector>

namespace Action
{

/** The actions that are playing for triggers or for a film, drawn together: later priorities blend over
 *  earlier ones, and every device is sent to once. */
class Plays
{
public:
    struct Play
    {
        std::string id;    /**< the binding or the look */
        std::string event; /**< what started it */
        Player      player;
        bool        active = true; /**< the event lasts */
    };

    using PrepareFn = std::function<void()>;
    using ApplyFn = std::function<void(const Pack& pack, int local_ms)>;

    /** `prepare` runs before the first play of a row, `apply` for each play of a frame. */
    void SetCallbacks(PrepareFn prepare, ApplyFn apply);

    /** `lasting` false: the event is over at once, so that a while-active action plays once.
     *  `again`: in place of the play of `id` that may still run. */
    void Start(const std::string& id, const std::string& event, Pack pack, bool lasting, bool again);
    void Stop(const std::function<bool(const Play&)>& which);
    /** The event is over: while-active actions stop, the others run to their end. */
    void Release(const std::string& event);
    void StopAll() { plays_.clear(); }

    bool IsPlaying() const { return !plays_.empty(); }

    /** Move on and draw. False when nothing plays any more. */
    bool Tick(int dt_ms);
    void Draw();

private:
    std::vector<Play> plays_;
    PrepareFn         prepare_;
    ApplyFn           apply_;
};

} // namespace Action
