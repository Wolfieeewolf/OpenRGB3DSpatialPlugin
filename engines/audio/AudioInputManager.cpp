// SPDX-License-Identifier: GPL-2.0-or-later

#include "AudioInputManager.h"

#include <QMutexLocker>
#include <algorithm>
#include <cmath>

AudioInputManager* AudioInputManager::instance()
{
    static AudioInputManager* const manager = new AudioInputManager();
    return manager;
}

AudioInputManager::AudioInputManager()
{
    faders.fill(1.0f);
    heard_timer.setInterval(33);
    connect(&heard_timer, &QTimer::timeout, this, &AudioInputManager::Heard);
    unused_timer.setSingleShot(true);
    unused_timer.setInterval(3000);
    connect(&unused_timer, &QTimer::timeout, this, &AudioInputManager::stop);
    moved_timer.setSingleShot(true);
    moved_timer.setInterval(500);
    connect(&moved_timer, &QTimer::timeout, this, [this]() {
        if(reopen_selected && running)
        {
            StopCapture();
            StartCapture(*selected);
        }
        reopen_selected = false;
        emit DevicesChanged();
    });
}

/** A device came or went. reopen: what is listened to may be another one now. */
void AudioInputManager::DevicesMoved(bool reopen)
{
    reopen_selected |= reopen;
    moved_timer.start();
}

void AudioInputManager::setDeviceByIndex(int index)
{
    if(index < 0 || index >= (int)devices.size() || selected == devices[(size_t)index])
    {
        return;
    }
    const bool was_running = running;
    stop();
    selected = devices[(size_t)index];
    if(was_running)
    {
        start();
    }
}

void AudioInputManager::Listen()
{
    unused_timer.start();
    start();
}

void AudioInputManager::start()
{
    if(running || !selected)
    {
        return;
    }
    mixer = AudioMixer();
    StartCapture(*selected);
    running = true;
    heard_timer.start();
}

void AudioInputManager::stop()
{
    if(!running)
    {
        return;
    }
    running = false;
    heard_timer.stop();
    StopCapture();
    {
        QMutexLocker lock(&mutex);
        now = AudioMixer::Sound();
    }
    emit Heard();
}

void AudioInputManager::setFader(int channel, float gain)
{
    if(channel >= 0 && channel < AudioMixer::kChannels)
    {
        QMutexLocker lock(&mutex);
        faders[(size_t)channel] = std::clamp(gain, 0.0f, 2.0f);
    }
}

/** The faders on the spectrum: where channels share a pitch, the louder one there has the most say. */
static void MixSpectrum(AudioMixer::Sound& heard, const std::array<float, AudioMixer::kChannels>& faders)
{
    struct Range
    {
        float low_hz;
        float high_hz;
    };
    /* In the order of AudioMixer::Channel. */
    static constexpr std::array<Range, AudioMixer::kChannels> kRanges = {{
        {40.0f, 125.0f}, {170.0f, 7000.0f}, {5000.0f, 16000.0f}, {40.0f, 260.0f}, {200.0f, 4000.0f}, {200.0f, 8000.0f}}};
    const float octaves = std::log2(AudioMixer::kHighHz / AudioMixer::kLowHz);
    for(size_t x = 0; x < heard.spectrum.size(); ++x)
    {
        const float at = octaves * ((float)x + 0.5f) / (float)heard.spectrum.size();
        float all = 0.0f;
        float kept = 0.0f;
        for(size_t c = 0; c < kRanges.size(); ++c)
        {
            /* Fades out over half an octave past its ends. */
            const float below = std::log2(kRanges[c].low_hz / AudioMixer::kLowHz) - at;
            const float above = at - std::log2(kRanges[c].high_hz / AudioMixer::kLowHz);
            const float here = std::clamp(1.0f - 2.0f * std::max(below, above), 0.0f, 1.0f) * (0.05f + heard.channels[c]);
            all += here;
            kept += here * faders[c];
        }
        if(all > 0.0f)
        {
            heard.spectrum[x] = std::min(1.0f, heard.spectrum[x] * kept / all);
        }
    }
}

AudioMixer::Sound AudioInputManager::Hear() const
{
    QMutexLocker lock(&mutex);
    AudioMixer::Sound heard = now;
    MixSpectrum(heard, faders);
    float before = 0.0f;
    float after = 0.0f;
    for(size_t c = 0; c < faders.size(); ++c)
    {
        before += heard.channels[c];
        heard.channels[c] = std::min(1.0f, heard.channels[c] * faders[c]);
        heard.strength[c] = std::min(1.0f, heard.strength[c] * faders[c]);
        after += heard.channels[c];
    }
    if(before > 0.0f)
    {
        heard.level = std::min(1.0f, heard.level * after / before);
    }
    return heard;
}

void AudioInputManager::SetSampleRate(int rate)
{
    mixer.SetSampleRate(rate);
}

void AudioInputManager::Feed(const float* samples, int frames)
{
    mixer.Feed(samples, frames);
    QMutexLocker lock(&mutex);
    now = mixer.Now();
}
