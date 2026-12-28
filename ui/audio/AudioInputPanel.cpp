// SPDX-License-Identifier: GPL-2.0-or-later

#include "AudioInputPanel.h"
#include "AudioInputManager.h"
#include "AudioMixerStrip.h"
#include "EffectLabeledComboRow.h"
#include "EffectSectionHeading.h"
#include "EffectSliderPromote.h"
#include "OpenRGB3DSpatialTab.h"
#include "ui_AudioInputPanel.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>

#include <algorithm>

static constexpr int kDefaultFader = 100;

namespace
{
struct StripText
{
    const char* key; /* in the settings */
    const char* name;
    const char* tooltip;
};
} // namespace

/* In the order of AudioMixer::Channel. */
static constexpr StripText kStrips[AudioMixer::kChannels] = {
    {"kick", "Kick", "The bass drum"},
    {"snare", "Snare", "Snare drum and claps"},
    {"hats", "Hats", "Hi-hats and cymbals"},
    {"bass", "Bass", "Low notes that last"},
    {"vocals", "Vocals", "Voices, and what else is in the middle of the stereo sound"},
    {"melody", "Melody", "Guitars, keys and synths, mostly from the sides of the stereo sound"}};

AudioInputPanel::AudioInputPanel(QWidget* parent)
    : QGroupBox(parent)
    , ui(new Ui::AudioInputPanel)
{
    ui->setupUi(this);
    save_timer_.setSingleShot(true);
    save_timer_.setInterval(400);
}

AudioInputPanel::~AudioInputPanel()
{
    delete ui;
}

void AudioInputPanel::bindTab(OpenRGB3DSpatialTab* tab)
{
    tab_ = tab;
    AudioInputManager* const audio = AudioInputManager::instance();

    QComboBox* const device = ui->deviceRow->combo();
    ui->deviceRow->setCaptionText(QStringLiteral("Audio device:"));
    device->setMinimumWidth(200);
    device->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    AlignCaptionLabels({ui->deviceRow->captionLabel()}, 110);
    ui->mixerHeading->setTitle(QStringLiteral("Mixer"));
    ui->mixerHeading->setToolTip(QStringLiteral(
        "Each meter shows one part of the music while an audio effect runs. A fader makes that part count for more or "
        "less in every audio effect; at 0 it is off."));

    addMixer();
    loadSettings();
    showDevices();
    audio->Watch();
    connect(audio, &AudioInputManager::DevicesChanged, this, &AudioInputPanel::showDevices);

    connect(&save_timer_, &QTimer::timeout, this, &AudioInputPanel::saveSettings);
    connect(device, &QComboBox::currentIndexChanged, this, [this, audio, device](int index) {
        wanted_device_ = device->currentText();
        audio->setDeviceByIndex(index);
        save_timer_.start();
    });
    connect(ui->mixerResetButton, &QPushButton::clicked, this, &AudioInputPanel::resetMixer);
    connect(audio, &AudioInputManager::Heard, this, &AudioInputPanel::showSound);

    setVisible(false);
}

void AudioInputPanel::shutDown()
{
    if(save_timer_.isActive())
    {
        save_timer_.stop();
        saveSettings();
    }
    AudioInputManager::instance()->Unwatch();
    AudioInputManager::instance()->stop();
}

/** The devices there are now. The first one stands in while the one picked is not connected. */
void AudioInputPanel::showDevices()
{
    AudioInputManager* const audio = AudioInputManager::instance();
    QComboBox* const device = ui->deviceRow->combo();
    const QSignalBlocker block(device);
    device->clear();
    device->addItems(audio->listInputDevices());
    device->setEnabled(device->count() > 0);
    if(device->count() == 0)
    {
#if defined(__APPLE__)
        device->addItem(QStringLiteral("Audio capture is not available on macOS yet"));
#elif defined(__linux__)
        device->addItem(QStringLiteral("No audio sources (needs pactl and parec)"));
#else
        device->addItem(QStringLiteral("No audio devices detected"));
#endif
        return;
    }
    device->setCurrentIndex(std::max(device->findText(wanted_device_), 0));
    audio->setDeviceByIndex(device->currentIndex());
}

void AudioInputPanel::addMixer()
{
    AudioInputManager* const audio = AudioInputManager::instance();
    for(int channel = 0; channel < AudioMixer::kChannels; ++channel)
    {
        const StripText& text = kStrips[channel];
        AudioMixerStrip* const strip =
            new AudioMixerStrip(QString::fromLatin1(text.name), QString::fromLatin1(text.tooltip));
        connect(strip->fader(), &QSlider::valueChanged, this, [this, audio, channel](int v) {
            audio->setFader(channel, v / 100.0f);
            save_timer_.start();
        });
        strips_.push_back(strip);
        ui->mixerRow->addWidget(strip, 1);
    }
}

void AudioInputPanel::loadSettings()
{
    AudioInputManager* const audio = AudioInputManager::instance();
    const nlohmann::json settings = tab_->GetPluginSettings();
    const nlohmann::json saved = settings.contains("Audio") && settings["Audio"].is_object() ? settings["Audio"]
                                                                                             : nlohmann::json::object();
    /* By name: the order changes when devices come and go. */
    const nlohmann::json name = saved.value("Device", nlohmann::json());
    wanted_device_ = name.is_string() ? QString::fromStdString(name.get<std::string>()) : QString();
    const nlohmann::json mixer = saved.value("Mixer", nlohmann::json());
    for(size_t channel = 0; channel < strips_.size(); ++channel)
    {
        const nlohmann::json value = mixer.is_object() ? mixer.value(kStrips[channel].key, nlohmann::json()) : nlohmann::json();
        strips_[channel]->showFader(value.is_number() ? value.get<int>() : kDefaultFader);
        audio->setFader((int)channel, strips_[channel]->fader()->value() / 100.0f);
    }
}

void AudioInputPanel::saveSettings()
{
    nlohmann::json mixer = nlohmann::json::object();
    for(size_t channel = 0; channel < strips_.size(); ++channel)
    {
        mixer[kStrips[channel].key] = strips_[channel]->fader()->value();
    }
    nlohmann::json audio = {{"Mixer", mixer}};
    if(!wanted_device_.isEmpty())
    {
        audio["Device"] = wanted_device_.toStdString();
    }
    nlohmann::json settings = tab_->GetPluginSettings();
    settings["Audio"] = audio;
    tab_->SetPluginSettings(settings);
}

void AudioInputPanel::resetMixer()
{
    for(AudioMixerStrip* strip : strips_)
    {
        strip->fader()->setValue(kDefaultFader);
    }
}

void AudioInputPanel::showSound()
{
    const AudioMixer::Sound sound = AudioInputManager::instance()->Hear();
    for(size_t channel = 0; channel < strips_.size(); ++channel)
    {
        strips_[channel]->showLevel(sound.channels[channel]);
    }
}
