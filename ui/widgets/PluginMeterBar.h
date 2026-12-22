// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QColor>
#include <QProgressBar>

/** Thin rounded level bar for status cards (Minecraft, Game wrapper signal). Painted from the
    host palette (Documentation/UI-Cards.md): no style sheet. Keeps QProgressBar's range/value,
    so it can be promoted in Designer forms. Fill is the theme highlight unless a tone or a
    fixed colour is set. */
class PluginMeterBar : public QProgressBar
{
    Q_OBJECT

public:
    enum class Tone
    {
        Normal, /* theme highlight */
        Low,    /* amber: running, but weak */
        Bad,    /* red: failing */
    };

    explicit PluginMeterBar(QWidget* parent = nullptr);

    /** 0..1 of the bar, mapped onto the current range. */
    void setFraction(double fraction);
    void setTone(Tone tone);
    /** Fixed fill colour (e.g. health red); overrides the tone. Invalid colour = use the tone. */
    void setFillColor(const QColor& colour);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(class QPaintEvent* event) override;

private:
    Tone tone_ = Tone::Normal;
    QColor fixed_;
};
