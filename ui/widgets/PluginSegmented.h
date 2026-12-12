// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "PluginTheme.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QEnterEvent>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>

/** One part of a segmented choice (Documentation/UI-Cards.md): joined buttons in one rounded
    outline; the chosen one is tinted with the accent. Painted from the host palette. */
class PluginSegmentButton : public QAbstractButton
{
public:
    enum Position { Only, First, Middle, Last };

    explicit PluginSegmentButton(const QString& text, QWidget* parent = nullptr) : QAbstractButton(parent)
    {
        setText(text);
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::TabFocus);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void setPosition(Position position)
    {
        position_ = position;
        update();
    }

    QSize sizeHint() const override
    {
        QFont bold = font();
        bold.setBold(true);
        return QSize(QFontMetrics(bold).horizontalAdvance(text()) + 20, 26);
    }

    QSize minimumSizeHint() const override
    {
        return QSize(QFontMetrics(font()).horizontalAdvance(text()) + 8, 26);
    }

protected:
    void enterEvent(QEnterEvent* event) override
    {
        QAbstractButton::enterEvent(event);
        update();
    }

    void leaveEvent(QEvent* event) override
    {
        QAbstractButton::leaveEvent(event);
        update();
    }

    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QPalette& pal = palette();
        const qreal r = 6.0;
        const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const bool round_left = position_ == Only || position_ == First;
        const bool round_right = position_ == Only || position_ == Last;

        QPainterPath path;
        path.moveTo(box.left() + (round_left ? r : 0), box.top());
        path.lineTo(box.right() - (round_right ? r : 0), box.top());
        if(round_right)
        {
            path.quadTo(box.right(), box.top(), box.right(), box.top() + r);
            path.lineTo(box.right(), box.bottom() - r);
            path.quadTo(box.right(), box.bottom(), box.right() - r, box.bottom());
        }
        else
        {
            path.lineTo(box.right(), box.bottom());
        }
        path.lineTo(box.left() + (round_left ? r : 0), box.bottom());
        if(round_left)
        {
            path.quadTo(box.left(), box.bottom(), box.left(), box.bottom() - r);
            path.lineTo(box.left(), box.top() + r);
            path.quadTo(box.left(), box.top(), box.left() + r, box.top());
        }
        else
        {
            path.lineTo(box.left(), box.top());
        }
        path.closeSubpath();

        QColor fill = Qt::transparent;
        if(isChecked())
        {
            fill = PluginTheme::WithAlpha(PluginTheme::Accent(pal), 38);
        }
        else if(underMouse())
        {
            fill = PluginTheme::Line(pal, 14, 18);
        }
        painter.setPen(QPen(isChecked() ? PluginTheme::WithAlpha(PluginTheme::Accent(pal), 150)
                                        : PluginTheme::Line(pal, 50, 60), 1.0));
        painter.setBrush(fill);
        painter.drawPath(path);

        QFont f = font();
        f.setBold(isChecked());
        painter.setFont(f);
        const QColor accent_text = PluginTheme::IsDark(pal) ? PluginTheme::Accent(pal).lighter(135)
                                                            : PluginTheme::Accent(pal).darker(135);
        painter.setPen(isChecked() ? accent_text
                       : underMouse() ? pal.color(QPalette::WindowText) : PluginTheme::MutedText(pal));
        painter.drawText(rect(), Qt::AlignCenter, text());

        if(hasFocus())
        {
            painter.setPen(QPen(PluginTheme::Accent(pal), 1.0, Qt::DotLine));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(box.adjusted(2, 2, -2, -2), 3.0, 3.0);
        }
    }

private:
    Position position_ = Only;
};

/** Lays buttons out as one segmented choice (exclusive, no gap between them). */
inline QHBoxLayout* PluginMakeSegmented(std::initializer_list<PluginSegmentButton*> buttons, QObject* group_parent)
{
    QHBoxLayout* row = new QHBoxLayout();
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    QButtonGroup* group = new QButtonGroup(group_parent);
    const int count = (int)buttons.size();
    int i = 0;
    for(PluginSegmentButton* b : buttons)
    {
        b->setPosition(count == 1 ? PluginSegmentButton::Only
                       : i == 0 ? PluginSegmentButton::First
                       : i == count - 1 ? PluginSegmentButton::Last
                       : PluginSegmentButton::Middle);
        group->addButton(b);
        row->addWidget(b, 1);
        ++i;
    }
    return row;
}
