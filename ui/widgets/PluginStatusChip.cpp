// SPDX-License-Identifier: GPL-2.0-or-later

#include "PluginStatusChip.h"

#include <QEvent>
#include <QFontMetrics>
#include <QPainter>

static constexpr int kChipPadX = 8;
static constexpr int kChipPadY = 2;

PluginStatusChip::PluginStatusChip(QWidget* parent)
    : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    hide();
}

void PluginStatusChip::setStatus(const QString& text, PluginTheme::Status status)
{
    if(text == text_ && status == status_)
    {
        return;
    }
    text_ = text;
    status_ = status;
    setVisible(!text_.isEmpty());
    setAccessibleName(text_);
    updateGeometry();
    update();
}

QSize PluginStatusChip::sizeHint() const
{
    const QFontMetrics fm(font());
    /* + the status dot and its gap */
    return QSize(fm.horizontalAdvance(text_) + 2 * kChipPadX + 11, fm.height() + 2 * kChipPadY);
}

QSize PluginStatusChip::minimumSizeHint() const
{
    return sizeHint();
}

void PluginStatusChip::paintEvent(QPaintEvent* /*event*/)
{
    if(text_.isEmpty())
    {
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QColor colour = PluginTheme::StatusColor(palette(), status_);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const bool dark = PluginTheme::IsDark(palette());
    painter.setPen(QPen(PluginTheme::WithAlpha(colour, dark ? 130 : 110), 1.0));
    painter.setBrush(PluginTheme::WithAlpha(colour, dark ? 40 : 28));
    painter.drawRoundedRect(r, r.height() / 2.0, r.height() / 2.0);
    /* Dot in the status colour; the words in normal text so they read on any accent. */
    const qreal dot = 6.0;
    const QRectF dot_rect(r.left() + 7.0, r.center().y() - dot / 2.0, dot, dot);
    painter.setPen(Qt::NoPen);
    painter.setBrush(colour);
    painter.drawEllipse(dot_rect);
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawText(QRectF(dot_rect.right() + 5.0, r.top(), r.width() - dot - 17.0, r.height()),
                     Qt::AlignVCenter | Qt::AlignLeft, text_);
}

void PluginStatusChip::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if(event->type() == QEvent::FontChange)
    {
        updateGeometry();
    }
}
