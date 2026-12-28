// SPDX-License-Identifier: GPL-2.0-or-later

#include "FollowMusic.h"
#include "AudioInputManager.h"

#include <algorithm>

static constexpr const char* kKey = "follow_music";

void FollowMusic::Next(float time, bool preview)
{
    if(time < last_time_)
    {
        ahead_ = 0.0f; /* started again */
    }
    const float dt = last_time_ == std::numeric_limits<float>::lowest() ? 0.0f : std::clamp(time - last_time_, 0.0f, 0.1f);
    last_time_ = time;
    gain_ = 1.0f;
    if(!on || preview)
    {
        return;
    }

    AudioInputManager::instance()->Listen();
    level_ = FollowAudio(level_, std::min(1.0f, 1.3f * AudioSourceLevel(AudioInputManager::instance()->Hear(), source)), 0.5f, dt);
    const float much = strength / 100.0f;
    if(changes != Light)
    {
        /* From a fifth of its speed up to six times. */
        ahead_ += dt * much * (5.8f * level_ - 0.8f);
    }
    if(changes != Movement)
    {
        gain_ = 1.0f - 0.85f * much * (1.0f - level_);
    }
}

void FollowMusic::Save(nlohmann::json& settings) const
{
    settings[kKey] = {{"on", on}, {"source", AudioSourceName(source)}, {"changes", changes}, {"strength", strength}};
}

void FollowMusic::Load(const nlohmann::json& settings)
{
    on = false; /* a saved effect without it doesn't follow */
    const nlohmann::json::const_iterator saved = settings.find(kKey);
    if(saved == settings.end() || !saved->is_object())
    {
        return;
    }
    on = saved->value("on", false);
    source = AudioSourceNamed(saved->value("source", std::string()), source);
    changes = std::clamp(saved->value("changes", changes), (int)MovementAndLight, (int)Light);
    strength = std::clamp(saved->value("strength", strength), 0, 100);
}
