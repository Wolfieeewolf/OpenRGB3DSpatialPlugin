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
    return QSize(fm.horizontalAdvance(text_) + 2 * kChipPadX, fm.height() + 2 * kChipPadY);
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
    painter.setPen(Qt::NoPen);
    painter.setBrush(PluginTheme::WithAlpha(colour, PluginTheme::IsDark(palette()) ? 48 : 36));
    painter.drawRoundedRect(r, 4.0, 4.0);
    painter.setPen(colour);
    painter.drawText(rect(), Qt::AlignCenter, text_);
}

void PluginStatusChip::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if(event->type() == QEvent::FontChange)
    {
        updateGeometry();
    }
}
