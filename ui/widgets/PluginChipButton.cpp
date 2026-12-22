// SPDX-License-Identifier: GPL-2.0-or-later

#include "PluginChipButton.h"

#include <QEvent>
#include <QFontMetrics>
#include <QPainter>

static constexpr int kPadX = 8;
static constexpr int kPadY = 2; /* as PluginStatusChip, so the two line up */
static constexpr int kIconPx = 12;
static constexpr int kIconGap = 4;

PluginChipButton::PluginChipButton(QWidget* parent)
    : QAbstractButton(parent)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
}

void PluginChipButton::setAction(PluginTheme::Icon icon, const QString& text)
{
    if(icon == icon_ && text == this->text())
    {
        return;
    }
    icon_ = icon;
    setText(text);
    setAccessibleName(text);
    updateGeometry();
    update();
}

QSize PluginChipButton::sizeHint() const
{
    const QFontMetrics fm(font());
    return QSize(fm.horizontalAdvance(text()) + 2 * kPadX + kIconPx + kIconGap, fm.height() + 2 * kPadY);
}

QSize PluginChipButton::minimumSizeHint() const
{
    return sizeHint();
}

void PluginChipButton::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QPalette& pal = palette();
    const bool lit = isEnabled() && (underMouse() || hasFocus() || isDown());
    const QColor accent = PluginTheme::Accent(pal);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    painter.setPen(QPen(lit ? accent : PluginTheme::Line(pal, 90, 90), 1.0));
    painter.setBrush(lit ? PluginTheme::WithAlpha(accent, isDown() ? 90 : 45) : pal.color(QPalette::Button));
    painter.drawRoundedRect(r, r.height() / 2.0, r.height() / 2.0);

    const QRect icon_rect(kPadX - 1, (height() - kIconPx) / 2, kIconPx, kIconPx);
    PluginTheme::MakeIcon(icon_, pal, kIconPx).paint(&painter, icon_rect);
    painter.setPen(pal.color(isEnabled() ? QPalette::Active : QPalette::Disabled, QPalette::ButtonText));
    painter.drawText(QRect(icon_rect.right() + 1 + kIconGap, 0, width(), height()), Qt::AlignVCenter | Qt::AlignLeft, text());
}

void PluginChipButton::changeEvent(QEvent* event)
{
    QAbstractButton::changeEvent(event);
    if(event->type() == QEvent::FontChange)
    {
        updateGeometry();
    }
}
