// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef FLASHLIMITER_H
#define FLASHLIMITER_H

#include "RGBController.h"

#include <array>
#include <cstdint>
#include <vector>

/**
 * Keeps one device's lights from flashing fast enough to be harmful to people with photosensitive
 * epilepsy: never more than three flashes within a second (WCAG 2.3.1). It goes by each light and
 * each colour channel, so a red-blue flicker counts as much as black and white.
 *
 * Up to there colours pass untouched. A light that would flash more often glides to the average
 * of what it is asked to show, and is let go again once that has been calm for a second.
 */
class FlashLimiter
{
public:
    /** What light `led` may show instead of `color`. Asked again before NextFrame, the last answer
     *  counts and the earlier one never happened. */
    RGBColor Limit(unsigned int led, RGBColor color, std::int64_t now_ms);
    void NextFrame() { ++frame_; }

private:
    static constexpr int kChannels = 3;
    /** Three flashes are six turns between brighter and darker; the seventh starts the fourth. */
    static constexpr int kTurns = 7;

    struct Channel
    {
        float                            peak   = 0.0f; /* the furthest it got since the last turn */
        bool                             rising = false;
        int                              next   = 0;    /* the oldest entry in turns */
        std::array<std::int64_t, kTurns> turns{};       /* when; 0: none yet */
        float                            shown  = 0.0f;
    };
    struct Light
    {
        std::array<Channel, kChannels> channels;
        std::int64_t                   seen_ms    = 0; /* 0: never */
        std::int64_t                   calm_at_ms = 0; /* limited until then */
    };
    struct Entry
    {
        Light         now;
        Light         before; /* as the last frame left it */
        std::uint64_t frame = 0;
    };

    static bool Turned(Channel& channel, float value, std::int64_t now_ms);

    std::vector<Entry> lights_;
    std::uint64_t      frame_ = 1;
};

#endif
