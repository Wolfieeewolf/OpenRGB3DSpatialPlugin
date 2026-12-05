// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "PluginTheme.h"

#include <QPainter>
#include <QTabBar>

/** Flat text tabs for a card (Documentation/UI-Cards.md): the chosen tab in bold with an
    accent line under it, the others muted, over one hairline. Painted from the host palette;
    it is still a QTabBar, so keyboard and accessibility work as usual. */
class PluginTabBar : public QTabBar
{
public:
    explicit PluginTabBar(QWidget* parent = nullptr) : QTabBar(parent)
    {
        setDrawBase(false);
        setExpanding(false);
        setDocumentMode(true);
        setUsesScrollButtons(true);
        setElideMode(Qt::ElideNone);
        setCursor(Qt::PointingHandCursor);
    }

protected:
    QSize tabSizeHint(int index) const override
    {
        QFont bold = font();
        bold.setBold(true);
        const int text_w = QFontMetrics(bold).horizontalAdvance(tabText(index));
        return QSize(text_w + 2 * kPad, kHeight);
    }

    QSize minimumTabSizeHint(int index) const override
    {
        return tabSizeHint(index);
    }

    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QPalette& pal = palette();

        painter.setPen(QPen(PluginTheme::Line(pal, 40, 55), 1.0));
        painter.drawLine(QPointF(0, height() - 0.5), QPointF(width(), height() - 0.5));

        for(int i = 0; i < count(); ++i)
        {
            const QRect r = tabRect(i);
            const bool current = (i == currentIndex());
            QFont f = font();
            f.setBold(current);
            painter.setFont(f);
            painter.setPen(current ? pal.color(QPalette::WindowText) : PluginTheme::MutedText(pal));
            painter.drawText(r.adjusted(0, 0, 0, -3), Qt::AlignCenter, tabText(i));
            if(current)
            {
                painter.setPen(Qt::NoPen);
                painter.setBrush(PluginTheme::Accent(pal));
                painter.drawRoundedRect(QRectF(r.left() + kPad - 4, height() - 3, r.width() - 2 * kPad + 8, 3), 1.5, 1.5);
            }
            if(hasFocus() && current)
            {
                painter.setPen(QPen(PluginTheme::Accent(pal), 1.0, Qt::DotLine));
                painter.setBrush(Qt::NoBrush);
                painter.drawRoundedRect(QRectF(r).adjusted(2.5, 3.5, -2.5, -5.5), 3.0, 3.0);
            }
        }
    }

private:
    static constexpr int kPad = 10;
    static constexpr int kHeight = 30;
};
