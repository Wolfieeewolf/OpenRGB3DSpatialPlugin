// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef EFFECTSLIDERROW_H
#define EFFECTSLIDERROW_H

#include <QMetaObject>
#include <QString>
#include <QWidget>
#include <functional>

class QLabel;
class QObject;
class QSlider;
class QSpinBox;

namespace Ui {
class EffectSliderRow;
}

/** The tip of a value box: the slider's, and what the box is for. */
inline QString EffectSpinOverSliderTip(const QString& base_tip)
{
    return base_tip + QStringLiteral("\nType here for an exact value; use the slider for larger jumps.");
}

/** The plugin's control for a whole number: a slider and, on the same line, a box with the value. */
class EffectSliderRow : public QWidget
{
    Q_OBJECT
public:
    explicit EffectSliderRow(QWidget* parent = nullptr);
    ~EffectSliderRow() override;

    void setCaptionText(const QString& text);
    void setValueLabelMinimumWidth(int width);
    void setSuffix(const QString& suffix);

    QSlider* slider() const;
    QSpinBox* spinBox() const;
    QLabel* captionLabel() const;

    void configure(int min, int max, int value, const QString& slider_tooltip = QString());

    /** Reparent an existing spin into this row (keeps the caller's pointer valid). */
    void adoptExistingSpin(QSpinBox* spin);

    void syncSliderValue(int value, const std::function<QString(int)>& format_value = nullptr);

    /** Text of format_value that is more than the number and a unit takes the box's place. */
    void bindValueChanged(QObject* owner,
                          const std::function<void(int)>& apply_value,
                          const std::function<QString(int)>& format_value,
                          const std::function<void()>& changed = nullptr);

private:
    void wireSpinSliderLink();
    void applyFormattedLabel(int value, const std::function<QString(int)>& format_value);

    Ui::EffectSliderRow* ui = nullptr;
    bool spin_slider_linked_ = false;
    /* One value binding per row: rebinding (e.g. the room output panel moving to another
       layer) replaces it instead of stacking a second handler on every tick. */
    QMetaObject::Connection value_connection_;
};

#endif
