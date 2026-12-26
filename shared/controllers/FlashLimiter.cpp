// SPDX-License-Identifier: GPL-2.0-or-later

#include "FlashLimiter.h"

#include <algorithm>
#include <cmath>

/* A change smaller than this part of full brightness is no flash. */
static constexpr float kFlashStep = 0.1f;
static constexpr std::int64_t kWindowMs = 1000;
/* How long a limited light takes towards its average: slow enough that a 4 Hz strobe leaves less
   than kFlashStep of ripple. */
static constexpr float kGlideMs = 800.0f;
/* After it calmed down it goes back to the real colours over this long. */
static constexpr float kReleaseMs = 500.0f;
/* No frame for this long: a fresh start. */
static constexpr std::int64_t kForgetMs = 5000;

/** Follows one channel. True when this turn is one too many within the window. */
bool FlashLimiter::Turned(Channel& channel, float value, std::int64_t now_ms)
{
    const bool further = channel.rising ? value >= channel.peak : value <= channel.peak;
    if(further)
    {
        channel.peak = value;
        return false;
    }
    if(std::fabs(value - channel.peak) < kFlashStep)
    {
        return false;
    }
    channel.rising = !channel.rising;
    channel.peak   = value;
    channel.turns[(std::size_t)channel.next] = now_ms;
    channel.next = (channel.next + 1) % kTurns;
    const std::int64_t oldest = channel.turns[(std::size_t)channel.next];
    return oldest != 0 && now_ms - oldest < kWindowMs;
}

RGBColor FlashLimiter::Limit(unsigned int led, RGBColor color, std::int64_t now_ms)
{
    if(led >= lights_.size())
    {
        lights_.resize((std::size_t)led + 1u);
    }
    Entry& entry = lights_[led];
    if(entry.frame != frame_)
    {
        entry.before = entry.now;
        entry.frame  = frame_;
    }
    Light light = entry.before;

    const std::array<float, kChannels> wanted = {(float)RGBGetRValue(color) / 255.0f,
                                                 (float)RGBGetGValue(color) / 255.0f,
                                                 (float)RGBGetBValue(color) / 255.0f};
    if(light.seen_ms == 0 || now_ms - light.seen_ms > kForgetMs)
    {
        light = Light();
        for(std::size_t c = 0; c < wanted.size(); ++c)
        {
            light.channels[c].peak  = wanted[c];
            light.channels[c].shown = wanted[c];
        }
        light.seen_ms = now_ms;
        entry.now = light;
        return color;
    }

    bool too_many = false;
    for(std::size_t c = 0; c < wanted.size(); ++c)
    {
        too_many = Turned(light.channels[c], wanted[c], now_ms) || too_many;
    }
    if(too_many)
    {
        light.calm_at_ms = now_ms + kWindowMs;
    }

    const float passed  = (float)std::max<std::int64_t>(now_ms - light.seen_ms, 0);
    const float glide   = 1.0f - std::exp(-passed / kGlideMs);
    const float limited = light.calm_at_ms == 0
        ? 0.0f
        : std::clamp(1.0f - (float)(now_ms - light.calm_at_ms) / kReleaseMs, 0.0f, 1.0f);
    std::array<unsigned int, kChannels> out{};
    for(std::size_t c = 0; c < wanted.size(); ++c)
    {
        Channel& channel = light.channels[c];
        const float slow = channel.shown + (wanted[c] - channel.shown) * glide;
        channel.shown = wanted[c] + (slow - wanted[c]) * limited;
        out[c] = (unsigned int)std::lround(std::clamp(channel.shown, 0.0f, 1.0f) * 255.0f);
    }
    light.seen_ms = now_ms;
    entry.now = light;
    return ToRGBColor(out[0], out[1], out[2]);
}
