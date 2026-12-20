// SPDX-License-Identifier: GPL-2.0-or-later

#include "PluginMeterBar.h"
#include "PluginUiUtils.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

PluginMeterBar::PluginMeterBar(QWidget* parent)
    : QProgressBar(parent)
{
    setTextVisible(false);
    setRange(0, 1000);
    setValue(0);
    setFixedHeight(8);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumWidth(24);
}

void PluginMeterBar::setFraction(double fraction)
{
    const double f = std::clamp(fraction, 0.0, 1.0);
    setValue(minimum() + (int)std::lround(f * (double)(maximum() - minimum())));
}

void PluginMeterBar::setTone(Tone tone)
{
    if(tone_ == tone)
        return;
    tone_ = tone;
    update();
}

void PluginMeterBar::setFillColor(const QColor& colour)
{
    if(fixed_ == colour)
        return;
    fixed_ = colour;
    update();
}

QSize PluginMeterBar::sizeHint() const
{
    return QSize(120, 8);
}

QSize PluginMeterBar::minimumSizeHint() const
{
    return QSize(24, 8);
}

void PluginMeterBar::paintEvent(QPaintEvent*)
{
    const QPalette pal = palette();
    /* Track: window colour moved toward the text colour, so it fits light and dark themes. */
    const QColor track = PluginUiBlendColors(pal.color(QPalette::Window), pal.color(QPalette::WindowText), 0.18f);
    QColor fill = fixed_;
    if(!fill.isValid())
    {
        switch(tone_)
        {
            case Tone::Low: fill = QColor(230, 160, 50); break;
            case Tone::Bad: fill = QColor(220, 80, 70); break;
            default:        fill = pal.color(QPalette::Highlight); break;
        }
    }
    if(!isEnabled())
        fill = PluginUiBlendColors(fill, track, 0.6f);

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const qreal radius = r.height() / 2.0;
    p.setPen(Qt::NoPen);
    p.setBrush(track);
    p.drawRoundedRect(r, radius, radius);

    const int span = maximum() - minimum();
    const double f = span > 0 ? std::clamp((double)(value() - minimum()) / (double)span, 0.0, 1.0) : 0.0;
    if(f <= 0.0)
        return;
    QRectF fr = r;
    fr.setWidth(std::max(r.height(), r.width() * f));
    QPainterPath clip;
    clip.addRoundedRect(r, radius, radius);
    p.setClipPath(clip);
    p.setBrush(fill);
    p.drawRoundedRect(fr, radius, radius);
}
