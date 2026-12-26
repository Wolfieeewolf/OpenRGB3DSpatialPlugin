// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef AUDIOINPUTPANEL_H
#define AUDIOINPUTPANEL_H

#include <QGroupBox>
#include <QTimer>
#include <vector>

class QSlider;

namespace Ui {
class AudioInputPanel;
}

class OpenRGB3DSpatialTab;

/** Where the sound comes from, how loud, and the equalizer: the same for all audio effects. */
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
    void addEqSliders();
    void loadSettings();
    void saveSettings();
    void restoreDefaults();
    void resetEq();
    void setListening(bool listening);
    void showLevels(float level);

    Ui::AudioInputPanel* ui = nullptr;
    OpenRGB3DSpatialTab* tab_ = nullptr;
    std::vector<QSlider*> eq_sliders_;
    QTimer save_timer_; /**< one write per drag of a slider */
};

#endif
