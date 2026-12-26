// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTDOUBLESLIDERROW_H
#define EFFECTDOUBLESLIDERROW_H

#include <QWidget>
#include <functional>

class QDoubleSpinBox;
class QLabel;
class QObject;
class QSlider;

namespace Ui {
class EffectDoubleSliderRow;
}

/** EffectSliderRow for a number with decimals. */
class EffectDoubleSliderRow : public QWidget
{
    Q_OBJECT
public:
    /** Width every slider row's caption gets, so rows on one card line up. */
    static constexpr int kCaptionWidth = 96;

    explicit EffectDoubleSliderRow(QWidget* parent = nullptr);
    ~EffectDoubleSliderRow() override;

    void setCaptionText(const QString& text);
    void setSuffix(const QString& suffix);

    QSlider* slider() const;
    QDoubleSpinBox* spinBox() const;
    QLabel* captionLabel() const;

    void configure(double min,
                   double max,
                   double value,
                   int decimals = 1,
                   double single_step = 0.1,
                   const QString& slider_tooltip = QString());

    /** Reparent an existing spin into this row (keeps the caller's pointer valid). */
    void adoptExistingSpin(QDoubleSpinBox* spin);

    /** Moves an existing spin box and slider into this row. Whoever owns them keeps the two in step. */
    void adoptExistingSpinAndSlider(QDoubleSpinBox* spin, QSlider* slider);

    void syncSpinValue(double value);

    void bindValueChanged(QObject* owner,
                          const std::function<void(double)>& apply_value,
                          const std::function<void()>& changed = nullptr);

private:
    void wireSpinSliderLink();
    void syncSliderFromSpin();
    void syncSpinFromSlider(int slider_value);
    void applySliderChrome(const QString& slider_tooltip);

    void resetSpinSliderWiring();

    Ui::EffectDoubleSliderRow* ui = nullptr;
    QDoubleSpinBox* spin_ = nullptr;
    QSlider* slider_ = nullptr;
    bool spin_slider_linked_ = false;
    static constexpr int kSliderSteps = 1000;
    /* One slider position per spin step when that is finer than kSliderSteps (a 10 m range in
       1 mm steps), so the slider and its arrow keys move one step at a time. */
    int sliderSteps() const;
};

#endif
