// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef AUDIOREACTIVECOMMON_H
#define AUDIOREACTIVECOMMON_H

#include <nlohmann/json.hpp>
#include <string>

/** What an effect listens for. Low waits for beats, the others follow how loud it is. */
enum class AudioRegisterRole : int
{
    Low = 0,  /**< kick, bass */
    Mid = 1,  /**< voice, melody */
    High = 2, /**< sparkle, notes */
    Mixed = 3
};

enum class AudioPulseColorMode : int
{
    PerBeatCycle = 0,
    Uniform = 1,
    SpatialAlongRing = 2,
    FollowNotes = 3
};

/** The audio pulse shaders count the same way. */
enum class AudioBeatWaveMode : int
{
    ClassicWave = 0,
    FlashThenWave = 1,
    WaveOnBeat = 2,
    FlashOnBeat = 3,
    OffBeatWave = 4,
    RecedingClear = 5
};

struct AudioReactiveSettings3D
{
    int low_hz = 40;
    int high_hz = 12000;
    float smoothing = 0.55f;  /**< 0 .. 0.99 */
    float falloff = 1.1f;     /**< 0.2 .. 5 */
    float peak_boost = 1.08f; /**< 0.25 .. 5 */
    float wave_spread = 1.0f; /**< 0.25 .. 8 */
    float wave_decay = 1.0f;  /**< 0.12 .. 8 */
    AudioRegisterRole register_role = AudioRegisterRole::Mixed;
    AudioPulseColorMode pulse_color_mode = AudioPulseColorMode::SpatialAlongRing;
    AudioBeatWaveMode beat_wave_mode = AudioBeatWaveMode::ClassicWave;
};

/** What a look starts with: its `audio_preset` (level, beat, low_punch, high_sparkle; anything else is the spectrum). */
AudioReactiveSettings3D AudioReactiveDefaults(const std::string& preset);
/** The range and the feel that go with a role. */
void ApplyAudioRegisterRole(AudioReactiveSettings3D& cfg, AudioRegisterRole role);

void AudioReactiveSaveToJson(nlohmann::json& j, const AudioReactiveSettings3D& cfg);
void AudioReactiveLoadFromJson(AudioReactiveSettings3D& cfg, const nlohmann::json& settings);

/** How loud it is in the look's range, 0..1. */
float SampleAudioVisualLevel(const AudioReactiveSettings3D& cfg);
/** Takes background noise away: softly closed below 0.10, open from 0.22. */
float AudioNoiseGate(float level);
/** A level as the look shows it: no hiss, sensitivity and edge on top. */
float ApplyAudioIntensity(float level, const AudioReactiveSettings3D& cfg);
/** The same for what moves; bass more eagerly. */
float ApplyAudioVisualIntensity(float level, const AudioReactiveSettings3D& cfg);

/** Finds the beats, never more than five a second. */
class AudioBeatDetector
{
public:
    /** How strong the beat is that falls in this frame, 0 for none. `threshold` 0..1. */
    float Next(float dt, const AudioReactiveSettings3D& cfg, float threshold);

private:
    float onset_ = 0.0f;
    float hold_ = 0.0f;
    bool  armed_ = true;
};

#endif
