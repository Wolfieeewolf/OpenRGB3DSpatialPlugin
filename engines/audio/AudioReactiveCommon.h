// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef AUDIOREACTIVECOMMON_H
#define AUDIOREACTIVECOMMON_H

#include "AudioMixer.h"

#include <nlohmann/json.hpp>
#include <array>
#include <cstdint>
#include <string>

/** What an effect listens to: a channel of the mixer, or several. */
enum class AudioSource : int
{
    Everything = 0,
    Drums = 1, /**< all drums; its hits are the kick and the snare */
    Kick = 2,
    Snare = 3,
    Hats = 4,
    Bass = 5,
    Vocals = 6,
    Melody = 7
};

enum class AudioPulseColorMode : int
{
    PerBeatCycle = 0,
    Uniform = 1,
    AlongShape = 2,
    FollowNotes = 3
};

struct AudioReactiveSettings3D
{
    AudioSource source = AudioSource::Everything;
    int low_hz = 40;          /**< what a spectrum shows */
    int high_hz = 16000;
    float smoothing = 0.55f;  /**< 0 .. 0.99 */
    float peak_boost = 1.08f; /**< 0.25 .. 5 */
    float wave_spread = 1.0f; /**< 0.25 .. 8 */
    float wave_decay = 1.0f;  /**< 0.12 .. 8 */
    float sharpness = 1.0f;   /**< of the waves, 0.2 .. 5 */
    AudioPulseColorMode pulse_color_mode = AudioPulseColorMode::AlongShape;
};

/** What a look starts with: its `audio_preset` (beat, low_punch or notes for looks that go by hits; stage, spectrum, chill). */
AudioReactiveSettings3D AudioReactiveDefaults(const std::string& preset);

void AudioReactiveSaveToJson(nlohmann::json& j, const AudioReactiveSettings3D& cfg);
void AudioReactiveLoadFromJson(AudioReactiveSettings3D& cfg, const nlohmann::json& settings);

/** A source as it is saved, and back. */
const char* AudioSourceName(AudioSource source);
AudioSource AudioSourceNamed(const std::string& name, AudioSource otherwise);
/** The channel with this name in a look (kick, snare, hats, bass, vocals, melody); -1 for none. */
int AudioChannelNamed(const std::string& name);
/** How loud the source is, 0..1. */
float AudioSourceLevel(const AudioMixer::Sound& sound, AudioSource source);
/** A level as the look shows it, with the sensitivity on top. */
float ApplyAudioIntensity(float level, const AudioReactiveSettings3D& cfg);
/** One step towards `target`: down as slowly as `lag` (0 .. 0.99) says, up in half the time, but never at once. */
float FollowAudio(float value, float target, float lag, float dt);

/** Dance music takes the bass away, winds up, and brings it back. */
class AudioDropDetector
{
public:
    void Next(float dt, const AudioMixer::Sound& sound);
    /** 0..1: how long the music has gone on without its bass. */
    float Build() const { return build_; }
    /** 1 when the bass comes back after that, then slowly down. */
    float Drop() const { return drop_; }

private:
    float without_ = 0.0f; /* seconds */
    float back_ = 0.0f;
    float build_ = 0.0f;
    float drop_ = 0.0f;
};

/** Hands on the hits of the source, never more than three a second. */
class AudioBeatDetector
{
public:
    /** How strong the hit is that falls in this frame, 0 for none. Weaker ones than `threshold` (0..1) don't count. */
    float Next(float dt, const AudioMixer::Sound& sound, const AudioReactiveSettings3D& cfg, float threshold);

private:
    std::array<std::uint32_t, AudioMixer::kChannels> seen_{};
    float hold_ = 0.0f;
    bool  first_ = true;
};

#endif
