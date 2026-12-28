// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTOUTPUTPANEL_H
#define EFFECTOUTPUTPANEL_H

#include <QWidget>

class EffectSliderRow;
class QSlider;

namespace Ui {
class EffectOutputPanel;
}

class EffectOutputPanel : public QWidget
{
public:
    EffectOutputPanel(unsigned int intensity,
                      unsigned int sharpness,
                      unsigned int smoothing,
                      unsigned int sampling_resolution,
                      unsigned int fps,
                      QWidget* parent = nullptr);
    ~EffectOutputPanel() override;

    QSlider* intensitySlider() const;
    QSlider* sharpnessSlider() const;
    QSlider* smoothingSlider() const;
    QSlider* samplingResolutionSlider() const;
    QSlider* fpsSlider() const;

private:
    Ui::EffectOutputPanel* ui = nullptr;
    EffectSliderRow* intensity_row_ = nullptr;
    EffectSliderRow* sharpness_row_ = nullptr;
    EffectSliderRow* smoothing_row_ = nullptr;
    EffectSliderRow* sampling_row_ = nullptr;
    EffectSliderRow* fps_row_ = nullptr;
};

#endif
