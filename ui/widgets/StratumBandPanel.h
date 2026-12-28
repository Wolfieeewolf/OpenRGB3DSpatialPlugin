// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef STRATUMBANDPANEL_H
#define STRATUMBANDPANEL_H

#include "EffectStratumBlend.h"

#include <QWidget>

class EffectLabeledComboRow;
class EffectSliderRow;
class PluginSegmentButton;

/** "Floor, middle and ceiling": the same everywhere, or each height with its own colour movement. One height
 *  at a time is on screen. */
class StratumBandPanel : public QWidget
{
    Q_OBJECT

public:
    explicit StratumBandPanel(QWidget* parent = nullptr);

    int layoutMode() const { return layout_mode_; }
    void setLayoutMode(int m);

    EffectStratumBlend::BandTuningPct tuning() const { return tuning_; }
    void setTuning(const EffectStratumBlend::BandTuningPct& t);

signals:
    void bandParametersChanged();

private:
    void syncWidgetsFromModel();
    void useExample(int example);
    void showExample();

    int layout_mode_ = 0;
    int band_ = 2; /* the height on screen: 0 floor, 1 middle, 2 ceiling */
    EffectStratumBlend::BandTuningPct tuning_{};

    PluginSegmentButton* same_ = nullptr;
    PluginSegmentButton* different_ = nullptr;
    PluginSegmentButton* band_buttons_[3] = {};
    QWidget* rows_ = nullptr;
    EffectLabeledComboRow* example_ = nullptr;
    EffectLabeledComboRow* movement_ = nullptr;
    EffectSliderRow* amount_ = nullptr;
    EffectSliderRow* shift_ = nullptr;
    EffectSliderRow* spread_ = nullptr;
    EffectSliderRow* speed_ = nullptr;
};

#endif
