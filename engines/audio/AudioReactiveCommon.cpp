// SPDX-License-Identifier: GPL-2.0-or-later

#include "AudioReactiveCommon.h"
#include "AudioInputManager.h"

#include <algorithm>
#include <cmath>

/* A beat has to stand out from the bass that goes on. */
static constexpr float kSustainReject = 0.82f;

void ApplyAudioRegisterRole(AudioReactiveSettings3D& cfg, AudioRegisterRole role)
{
    struct Feel
    {
        int low_hz;
        int high_hz;
        float smoothing;
        float peak_boost;
        float least_falloff;
    };
    static constexpr Feel kFeels[] = {
        {40, 180, 0.52f, 1.22f, 1.0f},
        {200, 4000, 0.62f, 1.12f, 1.0f},
        {2800, 14000, 0.72f, 1.18f, 1.05f},
        {40, 12000, 0.55f, 1.08f, 1.1f}
    };
    const Feel& feel = kFeels[(size_t)role];
    cfg.register_role = role;
    cfg.low_hz = feel.low_hz;
    cfg.high_hz = feel.high_hz;
    cfg.smoothing = feel.smoothing;
    cfg.peak_boost = feel.peak_boost;
    cfg.falloff = std::max(cfg.falloff, feel.least_falloff);
}

AudioReactiveSettings3D AudioReactiveDefaults(const std::string& preset)
{
    AudioReactiveSettings3D cfg;
    if(preset == "level")
    {
        ApplyAudioRegisterRole(cfg, AudioRegisterRole::Mid);
        cfg.falloff = 0.82f;
    }
    else if(preset == "beat")
    {
        ApplyAudioRegisterRole(cfg, AudioRegisterRole::Low);
        cfg.falloff = 1.0f;
        cfg.wave_decay = 1.15f;
    }
    else if(preset == "low_punch")
    {
        ApplyAudioRegisterRole(cfg, AudioRegisterRole::Low);
        cfg.smoothing = 0.50f;
        cfg.peak_boost = 1.28f;
        cfg.falloff = 1.05f;
        cfg.wave_spread = 1.05f;
        cfg.wave_decay = 1.05f;
    }
    else if(preset == "high_sparkle")
    {
        ApplyAudioRegisterRole(cfg, AudioRegisterRole::High);
        cfg.peak_boost = 1.22f;
        cfg.falloff = 1.05f;
        cfg.pulse_color_mode = AudioPulseColorMode::FollowNotes;
    }
    else
    {
        cfg.smoothing = 0.58f;
        cfg.falloff = 1.15f;
    }
    return cfg;
}

void AudioReactiveSaveToJson(nlohmann::json& j, const AudioReactiveSettings3D& cfg)
{
    j["low_hz"] = cfg.low_hz;
    j["high_hz"] = cfg.high_hz;
    /* Not "smoothing": that key is the Output shaping slider in the same JSON object. */
    j["audio_smoothing"] = cfg.smoothing;
    j["falloff"] = cfg.falloff;
    j["peak_boost"] = cfg.peak_boost;
    j["register_role"] = (int)cfg.register_role;
    j["pulse_color_mode"] = (int)cfg.pulse_color_mode;
    j["beat_wave_mode"] = (int)cfg.beat_wave_mode;
    j["wave_spread"] = cfg.wave_spread;
    j["wave_decay"] = cfg.wave_decay;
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
    Read(settings, "low_hz", 20, 20000, &cfg.low_hz);
    Read(settings, "high_hz", cfg.low_hz, 20000, &cfg.high_hz);
    Read(settings, "audio_smoothing", 0.0f, 0.99f, &cfg.smoothing);
    Read(settings, "falloff", 0.2f, 5.0f, &cfg.falloff);
    Read(settings, "peak_boost", 0.25f, 5.0f, &cfg.peak_boost);
    Read(settings, "register_role", AudioRegisterRole::Low, AudioRegisterRole::Mixed, &cfg.register_role);
    Read(settings, "pulse_color_mode", AudioPulseColorMode::PerBeatCycle, AudioPulseColorMode::FollowNotes, &cfg.pulse_color_mode);
    Read(settings, "beat_wave_mode", AudioBeatWaveMode::ClassicWave, AudioBeatWaveMode::RecedingClear, &cfg.beat_wave_mode);
    Read(settings, "wave_spread", 0.25f, 8.0f, &cfg.wave_spread);
    Read(settings, "wave_decay", 0.12f, 8.0f, &cfg.wave_decay);
}

float AudioNoiseGate(float level)
{
    level = std::clamp(level, 0.0f, 1.0f);
    const float open = std::clamp((level - 0.10f) / 0.12f, 0.0f, 1.0f);
    return level * open * open * (3.0f - 2.0f * open);
}

float ApplyAudioIntensity(float level, const AudioReactiveSettings3D& cfg)
{
    return std::pow(std::min(AudioNoiseGate(level) * cfg.peak_boost, 1.0f), cfg.falloff);
}

float ApplyAudioVisualIntensity(float level, const AudioReactiveSettings3D& cfg)
{
    const float shaped = ApplyAudioIntensity(level, cfg);
    return cfg.register_role == AudioRegisterRole::Low ? std::sqrt(shaped) : shaped;
}

/** The sound in the range. Notes help, but the range stays what counts. */
static float DriveLevel(const AudioReactiveSettings3D& cfg)
{
    const AudioInputManager* const audio = AudioInputManager::instance();
    const float low = (float)cfg.low_hz;
    const float high = (float)cfg.high_hz;
    const float level = audio->getBandSlowEnergyHz(low, high);
    switch(cfg.register_role)
    {
    case AudioRegisterRole::Low:
        return std::max(0.0f, audio->getBandTransientEnergyHz(low, high) - kSustainReject * level);
    case AudioRegisterRole::Mid:
        return 0.58f * level + 0.42f * std::max(audio->getNoteEnergyInHz(low, high), 0.88f * audio->getNoteDrive01());
    case AudioRegisterRole::High:
        return 0.62f * level + 0.38f * std::max(audio->getNoteEnergyInHz(low, high), audio->getNoteDrive01());
    case AudioRegisterRole::Mixed:
        break;
    }
    return 0.85f * level + 0.15f * audio->getNoteDrive01();
}

static float OnsetLevel(const AudioReactiveSettings3D& cfg)
{
    const AudioInputManager* const audio = AudioInputManager::instance();
    return cfg.register_role == AudioRegisterRole::Low
        ? audio->getBandOnsetLevel((float)cfg.low_hz, (float)cfg.high_hz)
        : audio->getOnsetLevel();
}

float SampleAudioVisualLevel(const AudioReactiveSettings3D& cfg)
{
    const float level = DriveLevel(cfg);
    /* Only bass gets a small lift from its beats; the others would flash. */
    return cfg.register_role == AudioRegisterRole::Low ? std::max(level, OnsetLevel(cfg) * 0.22f) : level;
}

float AudioBeatDetector::Next(float dt, const AudioReactiveSettings3D& cfg, float threshold)
{
    const float keep = std::min(cfg.smoothing, 0.85f);
    const float now = OnsetLevel(cfg);
    onset_ = keep * onset_ + (1.0f - keep) * now;
    if(hold_ > 0.0f)
    {
        hold_ -= dt;
        return 0.0f;
    }
    armed_ = armed_ || onset_ < threshold * 0.52f;

    const bool hit = armed_ && (onset_ >= threshold || now >= threshold * 1.08f);
    /* Loud bass alone is no beat; it only helps one that is nearly there. */
    const float drive = ApplyAudioVisualIntensity(DriveLevel(cfg), cfg);
    const bool helped = cfg.register_role == AudioRegisterRole::Low && drive >= 0.30f && onset_ >= threshold * 0.70f;
    if(!hit && !helped)
    {
        return 0.0f;
    }

    const float smooth = ApplyAudioVisualIntensity(onset_, cfg);
    const float sharp = ApplyAudioVisualIntensity(now, cfg);
    float strength = smooth;
    if(hit)
    {
        strength = std::max(strength, sharp * 0.88f);
    }
    if(helped)
    {
        strength = std::max(strength, drive * 0.72f);
    }
    if(hit && helped)
    {
        strength = std::max(strength, (drive + std::max(smooth, sharp)) * 0.48f);
    }
    strength = std::min(strength * 1.05f, 1.0f);
    if(strength < 0.08f)
    {
        return 0.0f;
    }
    hold_ = 0.20f;
    armed_ = false;
    return strength;
}
