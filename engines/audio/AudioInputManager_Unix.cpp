// SPDX-License-Identifier: GPL-2.0-or-later

/* Linux and macOS audio capture. Windows uses WASAPI (AudioInputManager_Wasapi.cpp).

   Linux: PulseAudio and PipeWire (through pipewire-pulse) both answer "pactl" and "parec",
   which most desktops install by default. "parec" turns any source into a plain 16-bit stereo
   stream, and the ".monitor" sources are the loopback of each output, like WASAPI loopback.
   Using the tools keeps the plugin free of extra libraries OpenRGB does not ship.

   macOS has no built-in loopback, so the list stays empty there for now. */

#ifndef _WIN32

#include "AudioInputManager.h"
#include "PluginLog.h"

#ifdef __linux__
#include <QProcess>
#include <QProcessEnvironment>
#endif

#include <cstring>

#ifdef __linux__
static constexpr int kParecRate = 48000;

namespace
{
struct PulseSource
{
    QString name;
    QString description;
    bool    monitor = false;
};
} // namespace

/* Parses "pactl list sources" with the C locale so the field names are always English. */
static std::vector<PulseSource> ListPulseSources()
{
    std::vector<PulseSource> sources;

    QProcess pactl;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    pactl.setProcessEnvironment(env);
    pactl.start(QStringLiteral("pactl"), {QStringLiteral("list"), QStringLiteral("sources")});
    if(!pactl.waitForStarted(2000))
    {
        LOG_WARNING("[Audio] \"pactl\" not found: install pulseaudio-utils (or libpulse on Arch) for audio effects");
        return sources;
    }
    if(!pactl.waitForFinished(3000) || pactl.exitCode() != 0)
    {
        pactl.kill();
        pactl.waitForFinished(500);
        LOG_WARNING("[Audio] \"pactl list sources\" failed; is PulseAudio or pipewire-pulse running?");
        return sources;
    }

    const QStringList lines = QString::fromUtf8(pactl.readAllStandardOutput()).split(QLatin1Char('\n'));
    PulseSource current;
    bool in_source = false;
    auto flush = [&]() {
        if(in_source && !current.name.isEmpty())
        {
            if(current.description.isEmpty())
            {
                current.description = current.name;
            }
            sources.push_back(current);
        }
        current   = PulseSource();
        in_source = false;
    };
    for(const QString& raw : lines)
    {
        if(raw.startsWith(QLatin1String("Source #")))
        {
            flush();
            in_source = true;
            continue;
        }
        const QString line = raw.trimmed();
        if(line.startsWith(QLatin1String("Name: ")))
        {
            current.name    = line.mid(6).trimmed();
            current.monitor = current.name.endsWith(QLatin1String(".monitor"));
        }
        else if(line.startsWith(QLatin1String("Description: ")))
        {
            current.description = line.mid(13).trimmed();
        }
    }
    flush();
    return sources;
}

QStringList AudioInputManager::listInputDevices()
{
    QStringList names;
    devices.clear();

    const std::vector<PulseSource> sources = ListPulseSources();
    if(sources.empty())
    {
        return names;
    }

    /* Loopback first, like Windows; the first entry follows whatever output is current. */
    names << QStringLiteral("Default output (Loopback)");
    devices.push_back({QStringLiteral("@DEFAULT_MONITOR@"), true});
    for(const PulseSource& source : sources)
    {
        if(source.monitor)
        {
            QString label = source.description;
            if(label.startsWith(QLatin1String("Monitor of ")))
            {
                label = label.mid(11);
            }
            names << label + QStringLiteral(" (Loopback)");
            devices.push_back({source.name, source.monitor});
        }
    }
    names << QStringLiteral("Default input");
    devices.push_back({QStringLiteral("@DEFAULT_SOURCE@"), false});
    for(const PulseSource& source : sources)
    {
        if(!source.monitor)
        {
            names << source.description;
            devices.push_back({source.name, source.monitor});
        }
    }
    return names;
}

void AudioInputManager::readParec()
{
    parec_pending.append(parec->readAllStandardOutput());
    /* What is left of a frame waits for its rest. */
    constexpr qsizetype kFrame = 2 * (qsizetype)sizeof(int16_t);
    const qsizetype whole = parec_pending.size() - parec_pending.size() % kFrame;
    if(whole <= 0)
    {
        return;
    }
    std::vector<int16_t> samples((size_t)whole / sizeof(int16_t));
    std::memcpy(samples.data(), parec_pending.constData(), (size_t)whole);
    parec_pending.remove(0, whole);
    std::vector<float> stereo(samples.size());
    for(size_t i = 0; i < samples.size(); ++i)
    {
        stereo[i] = (float)samples[i] / 32768.0f;
    }
    Feed(stereo.data(), (int)(stereo.size() / 2));
}

void AudioInputManager::StartCapture(const Device& device)
{
    parec = new QProcess(this);
    parec->setProcessChannelMode(QProcess::SeparateChannels);
    connect(parec, &QProcess::readyReadStandardOutput, this, [this]() { readParec(); });
    connect(parec, &QProcess::errorOccurred, this, [](QProcess::ProcessError error) {
        if(error == QProcess::FailedToStart)
        {
            LOG_WARNING("[Audio] \"parec\" not found: install pulseaudio-utils (or libpulse on Arch) for audio effects");
        }
    });
    connect(parec, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus) {
                LOG_WARNING("[Audio] parec stopped (exit %d): %s", code,
                            parec->readAllStandardError().trimmed().constData());
                QMutexLocker lock(&mutex);
                now = AudioMixer::Sound();
            });

    SetSampleRate(kParecRate);
    parec->start(QStringLiteral("parec"),
                 {QStringLiteral("--device=") + device.id,
                  QStringLiteral("--format=s16le"),
                  QStringLiteral("--rate=%1").arg(kParecRate),
                  QStringLiteral("--channels=2"),
                  QStringLiteral("--latency-msec=20"),
                  QStringLiteral("--client-name=OpenRGB 3D Spatial"),
                  QStringLiteral("--stream-name=Audio effects")});
}

void AudioInputManager::StopCapture()
{
    parec->disconnect(this);
    parec->kill();
    parec->waitForFinished(1000);
    delete parec;
    parec = nullptr;
    parec_pending.clear();
}

void AudioInputManager::Watch()
{
    pactl_events = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    pactl_events->setProcessEnvironment(env);
    connect(pactl_events, &QProcess::readyReadStandardOutput, this, [this]() {
        while(pactl_events->canReadLine())
        {
            /* "Event 'new' on source #5"; "on server" is another default. A changed source is only its volume. */
            const QByteArray line = pactl_events->readLine();
            if(line.contains("on server") || (line.contains("on source #") && !line.contains("'change'")))
            {
                DevicesMoved(true);
            }
        }
    });
    pactl_events->start(QStringLiteral("pactl"), {QStringLiteral("subscribe")});
}

void AudioInputManager::Unwatch()
{
    moved_timer.stop();
    if(!pactl_events)
    {
        return;
    }
    pactl_events->disconnect(this);
    pactl_events->kill();
    pactl_events->waitForFinished(1000);
    delete pactl_events;
    pactl_events = nullptr;
}

#else // macOS

void AudioInputManager::Watch()
{
}

void AudioInputManager::Unwatch()
{
}

QStringList AudioInputManager::listInputDevices()
{
    return QStringList();
}

void AudioInputManager::StartCapture(const Device&)
{
}

void AudioInputManager::StopCapture()
{
}

#endif

#endif // !_WIN32
