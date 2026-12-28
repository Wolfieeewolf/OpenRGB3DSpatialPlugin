// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef AUDIOMIXERSTRIP_H
#define AUDIOMIXERSTRIP_H

#include <QWidget>

class QSlider;

namespace Ui {
class AudioMixerStrip;
}

/** One channel of the mixer: its name, a meter and a fader. */
class AudioMixerStrip : public QWidget
{
public:
    AudioMixerStrip(const QString& name, const QString& tooltip, QWidget* parent = nullptr);
    ~AudioMixerStrip() override;

    /** 0..200, 100 is as heard. */
    QSlider* fader() const;
    void showFader(int value);
    void showLevel(float level);

private:
    Ui::AudioMixerStrip* ui = nullptr;
};

#endif
