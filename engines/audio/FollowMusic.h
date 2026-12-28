// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef FOLLOWMUSIC_H
#define FOLLOWMUSIC_H

#include "AudioReactiveCommon.h"

#include <nlohmann/json.hpp>
#include <limits>

/** Lets an effect that knows nothing of music move and glow with it. */
class FollowMusic
{
public:
    enum Changes : int
    {
        MovementAndLight = 0,
        Movement = 1,
        Light = 2
    };

    bool on = false;
    AudioSource source = AudioSource::Everything;
    int changes = MovementAndLight;
    int strength = 60; /**< percent */

    /** Once a frame, before Time and Gain. A single preview picture leaves the music out. */
    void Next(float time, bool preview);
    /** The effect's own clock: it runs ahead when the music is loud and dawdles when it is quiet. */
    float Time(float time) const { return time + ahead_; }
    /** How bright it is now, 0..1. */
    float Gain() const { return gain_; }

    void Save(nlohmann::json& settings) const;
    void Load(const nlohmann::json& settings);

private:
    float level_ = 0.0f;
    float ahead_ = 0.0f; /* seconds */
    float gain_ = 1.0f;
    float last_time_ = std::numeric_limits<float>::lowest();
};

#endif
