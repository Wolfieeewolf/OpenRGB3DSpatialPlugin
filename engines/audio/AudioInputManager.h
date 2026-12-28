// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef AUDIOINPUTMANAGER_H
#define AUDIOINPUTMANAGER_H

#include "AudioMixer.h"

#include <QByteArray>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <array>
#include <memory>
#include <vector>

class QProcess;

/** Listens to one audio device. Everything but Feed and SetSampleRate runs on the UI thread. */
class AudioInputManager : public QObject
{
    Q_OBJECT
public:
    static AudioInputManager* instance();

    /** Looks them up again. */
    QStringList listInputDevices();
    /** An entry of that list; goes on listening there when it was running. */
    void setDeviceByIndex(int index);

    /** An effect plays: listen, until a few seconds after the last one asked. */
    void Listen();
    void stop();

    /** How much of a channel the effects get to hear, 0..2. */
    void setFader(int channel, float gain);

    /** What there is to hear now, after the faders. */
    AudioMixer::Sound Hear() const;

    /** From the capture: left and right in turn. */
    void Feed(const float* samples, int frames);
    void SetSampleRate(int rate);

signals:
    void Heard(); /**< about 30 times a second, and once when it stops */

private:
    AudioInputManager();
    void start();

    struct Device
    {
        QString id;
        bool loopback = false; /**< what an output plays */
    };
    void StartCapture(const Device& device);
    void StopCapture();

    QTimer heard_timer;
    QTimer unused_timer;
    std::vector<Device> devices;
    int selected_index = -1;
    bool running = false;

    AudioMixer mixer; /**< the capture's own */

    /* The capture writes, the UI thread reads. */
    mutable QMutex mutex;
    AudioMixer::Sound now;
    std::array<float, AudioMixer::kChannels> faders;

#ifdef _WIN32
    class WasapiCapturer;
    std::shared_ptr<WasapiCapturer> capturer;
#elif defined(__linux__)
    /* "parec" streams a PulseAudio or PipeWire source as 16-bit stereo. */
    QProcess* parec = nullptr;
    QByteArray parec_pending;
    void readParec();
#endif
};

#endif
