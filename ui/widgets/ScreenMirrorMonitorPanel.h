// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCREENMIRRORMONITORPANEL_H
#define SCREENMIRRORMONITORPANEL_H

#include "ScreenMirror.h"

#include <QWidget>

class DisplayPlane3D;
class EffectSliderRow;
class QFormLayout;

namespace Ui {
class ScreenMirrorMonitorSettings;
}

/** Screen Mirror's settings of one display. Fills `settings.widgets`. */
class ScreenMirrorMonitorPanel : public QWidget
{
public:
    ScreenMirrorMonitorPanel(ScreenMirror* effect, ScreenMirror::MonitorSettings& settings, const DisplayPlane3D& plane,
                             QWidget* parent = nullptr);
    ~ScreenMirrorMonitorPanel() override;

private:
    typedef QPointer<QSlider> ScreenMirror::MonitorSettings::Widgets::*SliderOf;

    void WireRow(EffectSliderRow* row, SliderOf slider, const QString& tooltip, const QString& suffix = QString());
    void WireCheck(QCheckBox* box, bool checked, const QString& tooltip = QString());
    void AddGains(QFormLayout* form);
    void WireLinkedBars(EffectSliderRow* a, EffectSliderRow* b, QCheckBox* link);
    void ArrangeTiles();

    Ui::ScreenMirrorMonitorSettings* ui = nullptr;
    ScreenMirror* effect_ = nullptr;
    ScreenMirror::MonitorSettings& settings_;
};

#endif
