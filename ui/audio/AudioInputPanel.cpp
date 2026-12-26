// SPDX-License-Identifier: GPL-2.0-or-later

#include "AudioInputPanel.h"
#include "AudioEqBandColumn.h"
#include "AudioInputManager.h"
#include "EffectInfoLabel.h"
#include "EffectLabeledComboRow.h"
#include "EffectSectionHeading.h"
#include "EffectSliderPromote.h"
#include "EffectSliderRow.h"
#include "OpenRGB3DSpatialTab.h"
#include "PluginUiUtils.h"
#include "ui_AudioInputPanel.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>

#include <algorithm>
#include <cmath>

static constexpr int kDefaultGain = 100;
static constexpr int kDefaultDecay = 80;
static constexpr int kDefaultEq = 100;

static float GainOf(int slider)
{
    return slider / 10.0f;
}

static QString GainText(int slider)
{
    const float gain = GainOf(slider);
    return QString::number(gain, 'f', gain >= 10.0f ? 0 : 1) + QLatin1Char('x');
}

static QString DecayText(int slider)
{
    return QStringLiteral("%1%").arg(slider);
}

static QString HertzText(float hz)
{
    return hz < 1000.0f ? QString::number(std::lround(hz)) : QString::number(hz / 1000.0f, 'f', 1) + QLatin1Char('k');
}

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

    ui->levelBar->setFixedHeight(14);
    ui->gainRow->setCaptionText(QStringLiteral("Amplitude:"));
    ui->gainRow->setValueLabelMinimumWidth(48);
    ui->gainRow->configure(1, 500, kDefaultGain,
                           QStringLiteral("Capture amplitude (OpenRGB-style). Master level for all audio effects."));
    ui->decayRow->setCaptionText(QStringLiteral("Decay:"));
    ui->decayRow->setValueLabelMinimumWidth(40);
    ui->decayRow->configure(0, 99, kDefaultDecay,
                            QStringLiteral("How fast analyzer peaks fall (OpenRGB \u201cDecay\u201d). "
                                           "Higher = smoother, less twitchy."));
    QComboBox* const device = ui->deviceRow->combo();
    ui->deviceRow->setCaptionText(QStringLiteral("Audio device:"));
    device->setMinimumWidth(200);
    device->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    AlignCaptionLabels(
        {ui->gainRow->captionLabel(), ui->decayRow->captionLabel(), ui->deviceRow->captionLabel()}, 110);
    ApplyRightAlignedCaption(ui->levelCaption, 110);
    ApplyRightAlignedCaption(ui->spectrumCaption, 110);
    ui->eqHeading->setTitle(QStringLiteral("Equalizer"));
    ui->helpLabel->setText(QStringLiteral(
        "Same idea as OpenRGB Effects: pick a device, set Amplitude / Decay, shape the EQ. "
        "Each effect then chooses its Listen role."));
    PluginUiApplyMutedSecondaryLabel(ui->helpLabel->label());

    device->addItems(audio->listInputDevices());
    if(device->count() == 0)
    {
#if defined(__APPLE__)
        device->addItem(QStringLiteral("Audio capture is not available on macOS yet"));
#elif defined(__linux__)
        device->addItem(QStringLiteral("No audio sources (needs pactl and parec)"));
#else
        device->addItem(QStringLiteral("No audio devices detected"));
#endif
        device->setEnabled(false);
        ui->startButton->setEnabled(false);
    }
    addEqSliders();
    loadSettings();

    connect(&save_timer_, &QTimer::timeout, this, &AudioInputPanel::saveSettings);
    ui->gainRow->bindValueChanged(this, [audio](int v) { audio->setGain(GainOf(v)); }, GainText,
                                  [this]() { save_timer_.start(); });
    ui->decayRow->bindValueChanged(this, [audio](int v) { audio->setSmoothing(v / 100.0f); }, DecayText,
                                   [this]() { save_timer_.start(); });
    connect(device, &QComboBox::currentIndexChanged, this, [this, audio](int index) {
        audio->setDeviceByIndex(index);
        save_timer_.start();
    });
    connect(ui->startButton, &QPushButton::clicked, this, [this]() { setListening(true); });
    connect(ui->stopButton, &QPushButton::clicked, this, [this]() { setListening(false); });
    connect(ui->restoreDefaultsButton, &QPushButton::clicked, this, &AudioInputPanel::restoreDefaults);
    connect(ui->eqResetButton, &QPushButton::clicked, this, &AudioInputPanel::resetEq);
    connect(audio, &AudioInputManager::LevelUpdated, this, &AudioInputPanel::showLevels);

    setVisible(false);
}

void AudioInputPanel::shutDown()
{
    if(save_timer_.isActive())
    {
        save_timer_.stop();
        saveSettings();
    }
    setListening(false);
}

void AudioInputPanel::addEqSliders()
{
    AudioInputManager* const audio = AudioInputManager::instance();
    QWidget* const row = new QWidget();
    QHBoxLayout* const row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0, 0, 0, 0);
    row_layout->setSpacing(2);
    for(int band = 0; band < AudioInputManager::kBands; ++band)
    {
        const AudioInputManager::FrequencyRange range = audio->getBandRange(band);
        AudioEqBandColumn* const column = new AudioEqBandColumn();
        column->setCaptionText(HertzText(std::sqrt(range.low * range.high)));
        column->setCaptionToolTip(QStringLiteral("Band %1: %2–%3 Hz, louder or softer (0 to 2 times)")
                                      .arg(band + 1)
                                      .arg(std::lround(range.low))
                                      .arg(std::lround(range.high)));
        column->applyCaptionStyle();
        QSlider* const slider = column->gainSlider();
        slider->setValue(kDefaultEq);
        connect(slider, &QSlider::valueChanged, this, [this, audio, band](int v) {
            audio->setEqGain(band, v / 100.0f);
            save_timer_.start();
        });
        eq_sliders_.push_back(slider);
        row_layout->addWidget(column);
    }
    ui->eqScroll->setWidget(row);
}

void AudioInputPanel::loadSettings()
{
    AudioInputManager* const audio = AudioInputManager::instance();
    const nlohmann::json settings = tab_->GetPluginSettings();
    const nlohmann::json saved = settings.contains("Audio") && settings["Audio"].is_object() ? settings["Audio"]
                                                                                             : nlohmann::json::object();
    const auto number = [](const nlohmann::json& from, int otherwise) {
        return from.is_number() ? from.get<int>() : otherwise;
    };

    QComboBox* const device = ui->deviceRow->combo();
    if(device->isEnabled())
    {
        /* By name: the order changes when devices come and go. */
        const nlohmann::json name = saved.value("Device", nlohmann::json());
        const int found = name.is_string() ? device->findText(QString::fromStdString(name.get<std::string>())) : 0;
        device->setCurrentIndex(std::max(found, 0));
        audio->setDeviceByIndex(device->currentIndex());
    }
    ui->gainRow->syncSliderValue(number(saved.value("Gain", nlohmann::json()), kDefaultGain), GainText);
    audio->setGain(GainOf(ui->gainRow->slider()->value()));
    ui->decayRow->syncSliderValue(number(saved.value("Decay", nlohmann::json()), kDefaultDecay), DecayText);
    audio->setSmoothing(ui->decayRow->slider()->value() / 100.0f);

    const nlohmann::json eq = saved.value("Equalizer", nlohmann::json());
    if(eq.is_array() && eq.size() == eq_sliders_.size())
    {
        for(size_t band = 0; band < eq_sliders_.size(); ++band)
        {
            const QSignalBlocker block(eq_sliders_[band]);
            eq_sliders_[band]->setValue(number(eq[band], kDefaultEq));
            audio->setEqGain((int)band, eq_sliders_[band]->value() / 100.0f);
        }
    }
}

void AudioInputPanel::saveSettings()
{
    nlohmann::json eq = nlohmann::json::array();
    for(const QSlider* slider : eq_sliders_)
    {
        eq.push_back(slider->value());
    }
    nlohmann::json audio = {{"Gain", ui->gainRow->slider()->value()},
                            {"Decay", ui->decayRow->slider()->value()},
                            {"Equalizer", eq}};
    if(ui->deviceRow->combo()->isEnabled())
    {
        audio["Device"] = ui->deviceRow->combo()->currentText().toStdString();
    }
    nlohmann::json settings = tab_->GetPluginSettings();
    settings["Audio"] = audio;
    tab_->SetPluginSettings(settings);
}

void AudioInputPanel::restoreDefaults()
{
    ui->deviceRow->combo()->setCurrentIndex(0);
    ui->gainRow->slider()->setValue(kDefaultGain);
    ui->decayRow->slider()->setValue(kDefaultDecay);
    resetEq();
}

void AudioInputPanel::resetEq()
{
    for(QSlider* slider : eq_sliders_)
    {
        slider->setValue(kDefaultEq);
    }
}

void AudioInputPanel::setListening(bool listening)
{
    AudioInputManager* const audio = AudioInputManager::instance();
    if(listening)
    {
        audio->start();
    }
    else
    {
        audio->stop();
        ui->levelBar->setValue(0);
        ui->spectrumLabel->clear();
        ui->spectrumLabel->setText(QStringLiteral("Start listening to see spectrum"));
    }
    ui->startButton->setEnabled(!audio->isRunning() && ui->deviceRow->combo()->isEnabled());
    ui->stopButton->setEnabled(audio->isRunning());
}

void AudioInputPanel::showLevels(float level)
{
    if(!isVisible())
    {
        return;
    }
    ui->levelBar->setValue(qRound(level * (float)ui->levelBar->maximum()));

    QImage picture(280, 48, QImage::Format_RGB32);
    picture.fill(qRgb(26, 26, 26));
    const std::vector<float> bands = AudioInputManager::instance()->getBands();
    const int width = (picture.width() - 2) / (int)bands.size();
    QPainter painter(&picture);
    for(size_t i = 0; i < bands.size(); i++)
    {
        const int height = (int)((float)(picture.height() - 2) * std::min(bands[i], 1.0f));
        painter.fillRect(1 + (int)i * width, picture.height() - 1 - height, width - 1, height, QColor(80, 180, 255));
    }
    painter.end();
    ui->spectrumLabel->setPixmap(QPixmap::fromImage(picture));
}
