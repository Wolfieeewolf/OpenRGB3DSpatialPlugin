// SPDX-License-Identifier: GPL-2.0-or-later

#include "AudioReactiveCommon.h"

#include <algorithm>
#include <cmath>
#include <iterator>

/* As they are saved; in the order of AudioSource. */
static constexpr const char* kSourceNames[] = {"everything", "drums", "kick", "snare", "hats", "bass", "vocals", "melody"};

AudioReactiveSettings3D AudioReactiveDefaults(const std::string& preset)
{
    AudioReactiveSettings3D cfg;
    if(preset == "beat")
    {
        cfg.source = AudioSource::Drums;
        cfg.wave_decay = 0.8f;
    }
    else if(preset == "low_punch")
    {
        cfg.source = AudioSource::Kick;
        cfg.wave_spread = 1.05f;
        cfg.wave_decay = 1.05f;
    }
    else if(preset == "stage")
    {
        cfg.smoothing = 0.75f;
    }
    else if(preset == "spectrum")
    {
        cfg.smoothing = 0.82f;
    }
    else if(preset == "chill")
    {
        cfg.smoothing = 0.92f;
    }
    else if(preset == "notes")
    {
        cfg.source = AudioSource::Melody;
    }
    return cfg;
}

void AudioReactiveSaveToJson(nlohmann::json& j, const AudioReactiveSettings3D& cfg)
{
    j["listen_to"] = AudioSourceName(cfg.source);
    j["low_hz"] = cfg.low_hz;
    j["high_hz"] = cfg.high_hz;
    /* Not "smoothing": that key is the Output shaping slider in the same JSON object. */
    j["audio_smoothing"] = cfg.smoothing;
    j["peak_boost"] = cfg.peak_boost;
    j["pulse_color_mode"] = (int)cfg.pulse_color_mode;
    j["wave_spread"] = cfg.wave_spread;
    j["wave_decay"] = cfg.wave_decay;
    j["wave_sharpness"] = cfg.sharpness;
}

template<typename T>
static void Read(const nlohmann::json& settings, const char* key, T low, T high, T* value)
{
    const nlohmann::json::const_iterator it = settings.find(key);
    if(it != settings.end() && it->is_number())
    {
        *value = (T)std::clamp(it->get<double>(), (double)low, (double)high);
    }
}

void AudioReactiveLoadFromJson(AudioReactiveSettings3D& cfg, const nlohmann::json& settings)
{
    const nlohmann::json::const_iterator source = settings.find("listen_to");
    if(source != settings.end() && source->is_string())
    {
        cfg.source = AudioSourceNamed(source->get<std::string>(), cfg.source);
    }
    Read(settings, "low_hz", 20, 20000, &cfg.low_hz);
    Read(settings, "high_hz", cfg.low_hz, 20000, &cfg.high_hz);
    Read(settings, "audio_smoothing", 0.0f, 0.99f, &cfg.smoothing);
    Read(settings, "peak_boost", 0.25f, 5.0f, &cfg.peak_boost);
    Read(settings, "pulse_color_mode", AudioPulseColorMode::PerBeatCycle, AudioPulseColorMode::FollowNotes, &cfg.pulse_color_mode);
    Read(settings, "wave_spread", 0.25f, 8.0f, &cfg.wave_spread);
    Read(settings, "wave_decay", 0.12f, 8.0f, &cfg.wave_decay);
    Read(settings, "wave_sharpness", 0.2f, 5.0f, &cfg.sharpness);
}

const char* AudioSourceName(AudioSource source)
{
    return kSourceNames[(size_t)source];
}

AudioSource AudioSourceNamed(const std::string& name, AudioSource otherwise)
{
    for(size_t i = 0; i < std::size(kSourceNames); ++i)
    {
        if(name == kSourceNames[i])
        {
            return (AudioSource)i;
        }
    }
    return otherwise;
}

int AudioChannelNamed(const std::string& name)
{
    for(int channel = 0; channel < AudioMixer::kChannels; ++channel)
    {
        if(name == kSourceNames[channel + (int)AudioSource::Kick])
        {
            return channel;
        }
    }
    return -1;
}

float AudioSourceLevel(const AudioMixer::Sound& sound, AudioSource source)
{
    const std::array<float, AudioMixer::kChannels>& channels = sound.channels;
    switch(source)
    {
    case AudioSource::Drums:
        return std::max({channels[AudioMixer::Kick], channels[AudioMixer::Snare], 0.5f * channels[AudioMixer::Hats]});
    case AudioSource::Kick:
        return channels[AudioMixer::Kick];
    case AudioSource::Snare:
        return channels[AudioMixer::Snare];
    case AudioSource::Hats:
        return channels[AudioMixer::Hats];
    case AudioSource::Bass:
        return channels[AudioMixer::Bass];
    case AudioSource::Vocals:
        return channels[AudioMixer::Vocals];
    case AudioSource::Melody:
        return channels[AudioMixer::Melody];
    case AudioSource::Everything:
        break;
    }
    return sound.level;
}

float ApplyAudioIntensity(float level, const AudioReactiveSettings3D& cfg)
{
    return std::clamp(level * cfg.peak_boost, 0.0f, 1.0f);
}

float FollowAudio(float value, float target, float lag, float dt)
{
    constexpr float kMostRise = 7.0f; /* a second: from dark to full in four or five frames, so it never strobes */
    const float frames = dt * 30.0f * (target > value ? 2.0f : 1.0f);
    const float next = target + (value - target) * std::pow(std::clamp(lag, 0.0f, 0.99f), frames);
    return std::min(next, value + kMostRise * dt);
}

void AudioDropDetector::Next(float dt, const AudioMixer::Sound& sound)
{
    constexpr float kShortest = 2.5f; /* seconds: less is only a rest between two beats */
    const bool bass = std::max(sound.channels[AudioMixer::Kick], sound.channels[AudioMixer::Bass]) > 0.45f;
    if(bass)
    {
        back_ = without_ > kShortest ? 1.0f : back_;
        without_ = 0.0f;
    }
    else
    {
        without_ = sound.level > 0.05f ? without_ + dt : 0.0f;
    }
    const float wound_up = std::clamp((without_ - 1.0f) / 7.0f, 0.0f, 1.0f);
    build_ = FollowAudio(build_, wound_up, 0.8f, dt);
    back_ *= std::exp(-dt / 2.5f);
    drop_ = FollowAudio(drop_, back_, 0.5f, dt);
}

float AudioBeatDetector::Next(float dt, const AudioMixer::Sound& sound, const AudioReactiveSettings3D& cfg, float threshold)
{
    const auto listens = [&cfg](size_t channel) {
        const bool drum = channel == (size_t)AudioMixer::Kick || channel == (size_t)AudioMixer::Snare;
        return cfg.source == AudioSource::Everything || cfg.source == AudioSource::Drums
                   ? drum
                   : (int)channel == (int)cfg.source - (int)AudioSource::Kick;
    };
    float strength = 0.0f;
    for(size_t c = 0; c < seen_.size(); ++c)
    {
        if(sound.hits[c] != seen_[c] && !first_ && listens(c))
        {
            strength = std::max(strength, std::min(1.0f, sound.strength[c] * cfg.peak_boost));
        }
        seen_[c] = sound.hits[c];
    }
    first_ = false;
    hold_ = std::max(0.0f, hold_ - dt);
    if(strength < threshold || strength <= 0.0f || hold_ > 0.0f)
    {
        return 0.0f;
    }
    hold_ = 0.32f;
    return strength;
}
