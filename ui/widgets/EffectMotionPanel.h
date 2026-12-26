// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTMOTIONPANEL_H
#define EFFECTMOTIONPANEL_H

#include <QWidget>

class EffectSliderRow;
class QComboBox;
class QSlider;

namespace Ui {
class EffectMotionPanel;
}

class EffectMotionPanel : public QWidget
{
public:
    EffectMotionPanel(unsigned int speed,
                      unsigned int brightness,
                      unsigned int frequency,
                      unsigned int detail,
                      unsigned int size,
                      unsigned int fps,
                      QWidget* parent = nullptr);
    ~EffectMotionPanel() override;

    QSlider* speedSlider() const;
    QSlider* brightnessSlider() const;
    QSlider* frequencySlider() const;
    QSlider* detailSlider() const;
    QSlider* sizeSlider() const;
    QSlider* fpsSlider() const;
    QComboBox* pathAxisCombo() const;
    QComboBox* planeCombo() const;
    QSlider* thicknessSlider() const;
    QSlider* edgeFadeSlider() const;
    QSlider* countSlider() const;

private:
    Ui::EffectMotionPanel* ui = nullptr;
    EffectSliderRow* speed_row_ = nullptr;
    EffectSliderRow* brightness_row_ = nullptr;
    EffectSliderRow* frequency_row_ = nullptr;
    EffectSliderRow* detail_row_ = nullptr;
    EffectSliderRow* size_row_ = nullptr;
    EffectSliderRow* fps_row_ = nullptr;
    EffectSliderRow* thickness_row_ = nullptr;
    EffectSliderRow* edge_fade_row_ = nullptr;
    EffectSliderRow* count_row_ = nullptr;
};

#endif
