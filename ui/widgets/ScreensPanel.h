// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef SCREENSPANEL_H
#define SCREENSPANEL_H

#include "Screens.h"

#include <QWidget>
#include <string>

class CaptureZonesWidget;
class EffectSliderRow;
class QCheckBox;

namespace Ui {
class ScreensPanel;
}

/** Which displays an effect shows and what of them. Writes to `screens`, which has to outlive it. */
class ScreensPanel : public QWidget
{
    Q_OBJECT

public:
    explicit ScreensPanel(Screens& screens, QWidget* parent = nullptr);
    ~ScreensPanel() override;

    /** After the settings or the room's display planes changed. */
    void Refresh();

signals:
    void edited();

private:
    void WireSlider(EffectSliderRow* row, float Screens::Display::* value, float scale, int low, int high, const QString& tip);
    void WireCheck(QCheckBox* box, bool Screens::Display::* value, const QString& tip);
    void WireLinkedBars(EffectSliderRow* a, EffectSliderRow* b, QCheckBox* link);
    void ArrangeTiles();
    void Edited();
    void FillAddMenu();
    void ShowDisplay();
    void ShowStatus();
    std::string ShownName() const;
    /** The display the page is about; null without one. */
    Screens::Display* Shown() const;

    Ui::ScreensPanel* ui = nullptr;
    Screens& screens_;
    CaptureZonesWidget* zones_ = nullptr;
    bool showing_ = false; /* the controls are being set, not used */
    struct SliderOf
    {
        EffectSliderRow* row;
        float Screens::Display::* value;
        float scale;
    };
    std::vector<SliderOf> sliders_;
    struct CheckOf
    {
        QCheckBox* box;
        bool Screens::Display::* value;
    };
    std::vector<CheckOf> checks_;
};

#endif
