// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef CAPTUREZONESWIDGET_H
#define CAPTUREZONESWIDGET_H

#include "ScreenMirror.h"

#include <QWidget>

#include <string>

class CaptureAreaPreviewWidget;
class EffectDoubleSliderRow;
class EffectSliderRow;
class QDoubleSpinBox;
class QGroupBox;
class QSlider;

namespace Ui {
class CaptureZonesWidget;
}

/** A display's wave settings and the parts of its picture the lights use. */
class CaptureZonesWidget : public QWidget
{
    Q_OBJECT

public:
    CaptureZonesWidget(ScreenMirror::MonitorSettings& settings, const std::string& plane_name, QWidget* parent = nullptr);
    ~CaptureZonesWidget() override;

    QSlider* PropagationSpeedSlider() const;
    QDoubleSpinBox* WaveTimeSpin() const;
    QGroupBox* WaveGroup() const;
    QGroupBox* ZonesGroup() const;
    /** After the settings changed. */
    void Refresh();

signals:
    void valueChanged();

private:
    void SyncZoneButtons();
    void SyncWaveRows();

    Ui::CaptureZonesWidget* ui = nullptr;
    CaptureAreaPreviewWidget* preview_ = nullptr;
    EffectSliderRow* propagation_row_ = nullptr;
    EffectDoubleSliderRow* wave_time_row_ = nullptr;
};

#endif
