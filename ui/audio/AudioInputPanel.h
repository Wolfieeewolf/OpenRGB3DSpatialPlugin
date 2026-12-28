// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef AUDIOINPUTPANEL_H
#define AUDIOINPUTPANEL_H

#include <QGroupBox>
#include <QString>
#include <QTimer>
#include <vector>

class AudioMixerStrip;

namespace Ui {
class AudioInputPanel;
}

class OpenRGB3DSpatialTab;

/** Where the sound comes from, and the mixer: the same for all audio effects. */
class AudioInputPanel : public QGroupBox
{
    Q_OBJECT

public:
    explicit AudioInputPanel(QWidget* parent = nullptr);
    ~AudioInputPanel() override;

    void bindTab(OpenRGB3DSpatialTab* tab);
    /** Stop listening, before the tab goes. */
    void shutDown();

private:
    void addMixer();
    void showDevices();
    void loadSettings();
    void saveSettings();
    void resetMixer();
    void showSound();

    Ui::AudioInputPanel* ui = nullptr;
    OpenRGB3DSpatialTab* tab_ = nullptr;
    QString wanted_device_; /**< the one picked, also while it is not connected */
    std::vector<AudioMixerStrip*> strips_; /**< in the order of AudioMixer::Channel */
    QTimer save_timer_; /**< one write per drag of a fader */
};

#endif
