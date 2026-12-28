// SPDX-License-Identifier: GPL-2.0-or-later

#include "AudioMixerStrip.h"
#include "PluginUiUtils.h"
#include "ui_AudioMixerStrip.h"

#include <QSignalBlocker>

static QString FaderText(int value)
{
    return value == 0 ? QStringLiteral("Off") : QStringLiteral("%1%").arg(value);
}

AudioMixerStrip::AudioMixerStrip(const QString& name, const QString& tooltip, QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::AudioMixerStrip)
{
    ui->setupUi(this);
    ui->nameLabel->setText(name);
    ui->fader->setAccessibleName(name);
    ui->fader->setToolTip(tooltip);
    ui->nameLabel->setToolTip(tooltip);
    PluginUiApplyMutedSecondaryLabel(ui->valueLabel);
    connect(ui->fader, &QSlider::valueChanged, this, [this](int value) { ui->valueLabel->setText(FaderText(value)); });
}

AudioMixerStrip::~AudioMixerStrip()
{
    delete ui;
}

QSlider* AudioMixerStrip::fader() const
{
    return ui->fader;
}

void AudioMixerStrip::showFader(int value)
{
    const QSignalBlocker block(ui->fader);
    ui->fader->setValue(value);
    ui->valueLabel->setText(FaderText(ui->fader->value()));
}

void AudioMixerStrip::showLevel(float level)
{
    ui->meter->setValue(qRound(level * (float)ui->meter->maximum()));
}
