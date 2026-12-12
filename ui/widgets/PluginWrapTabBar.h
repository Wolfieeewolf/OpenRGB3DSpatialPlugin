// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "PluginTheme.h"

#include <QEvent>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>
#include <QVariant>
#include <QWidget>

#include <algorithm>
#include <functional>
#include <vector>

/** PluginTabBar's look for a narrow card (Documentation/UI-Cards.md): the same flat text tabs,
    but they wrap onto more lines instead of hiding behind scroll arrows. */
class PluginWrapTabBar : public QWidget
{
public:
    explicit PluginWrapTabBar(QWidget* parent = nullptr) : QWidget(parent)
    {
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }

    int addTab(const QString& text)
    {
        tabs_.push_back({text, QVariant(), QString()});
        if(current_ < 0)
        {
            current_ = 0;
        }
        updateGeometry();
        update();
        return count() - 1;
    }
    void     setTabData(int i, const QVariant& data) { if(valid(i)) tabs_[i].data = data; }
    QVariant tabData(int i) const { return valid(i) ? tabs_[i].data : QVariant(); }
    void     setTabToolTip(int i, const QString& tip) { if(valid(i)) tabs_[i].tip = tip; }
    int      count() const { return static_cast<int>(tabs_.size()); }
    int      currentIndex() const { return current_; }

    /** f runs with the new index whenever the chosen tab changes. */
    void onCurrentChanged(std::function<void(int)> f) { on_changed_ = std::move(f); }

    void setCurrentIndex(int i)
    {
        if(!valid(i) || i == current_)
        {
            return;
        }
        current_ = i;
        update();
        if(on_changed_)
        {
            on_changed_(i);
        }
    }

    bool  hasHeightForWidth() const override { return true; }
    int   heightForWidth(int w) const override { return rows(w) * kHeight; }
    QSize sizeHint() const override
    {
        int w = 0;
        for(int i = 0; i < count(); ++i)
        {
            w += tabWidth(i);
        }
        return QSize(w, heightForWidth(width() > 0 ? width() : w));
    }
    QSize minimumSizeHint() const override
    {
        int w = 0;
        for(int i = 0; i < count(); ++i)
        {
            w = std::max(w, tabWidth(i));
        }
        return QSize(w, kHeight);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QPalette& pal = palette();
        const std::vector<QRect> rects = layoutRects(width());
        const int line_count = rows(width());
        painter.setPen(QPen(PluginTheme::Line(pal, 40, 55), 1.0));
        for(int r = 1; r <= line_count; ++r)
        {
            const qreal y = r * kHeight - 0.5;
            painter.drawLine(QPointF(0, y), QPointF(width(), y));
        }
        for(int i = 0; i < count(); ++i)
        {
            const QRect& rect = rects[i];
            const bool current = (i == current_);
            QFont f = font();
            f.setBold(current);
            painter.setFont(f);
            painter.setPen(current ? pal.color(QPalette::WindowText) : PluginTheme::MutedText(pal));
            painter.drawText(rect.adjusted(0, 0, 0, -3), Qt::AlignCenter, tabs_[i].text);
            if(current)
            {
                painter.setPen(Qt::NoPen);
                painter.setBrush(PluginTheme::Accent(pal));
                painter.drawRoundedRect(QRectF(rect.left() + kPad - 4, rect.bottom() - 2, rect.width() - 2 * kPad + 8, 3),
                                        1.5, 1.5);
                if(hasFocus())
                {
                    painter.setPen(QPen(PluginTheme::Accent(pal), 1.0, Qt::DotLine));
                    painter.setBrush(Qt::NoBrush);
                    painter.drawRoundedRect(QRectF(rect).adjusted(2.5, 3.5, -2.5, -5.5), 3.0, 3.0);
                }
            }
        }
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        const int i = tabAt(event->position().toPoint());
        if(i >= 0)
        {
            setCurrentIndex(i);
        }
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if(event->key() == Qt::Key_Left || event->key() == Qt::Key_Right)
        {
            const int step = event->key() == Qt::Key_Left ? -1 : 1;
            setCurrentIndex((current_ + step + count()) % std::max(1, count()));
            return;
        }
        QWidget::keyPressEvent(event);
    }

    bool event(QEvent* event) override
    {
        if(event->type() == QEvent::ToolTip)
        {
            QHelpEvent* help = static_cast<QHelpEvent*>(event);
            const int i = tabAt(help->pos());
            if(i >= 0 && !tabs_[i].tip.isEmpty())
            {
                QToolTip::showText(help->globalPos(), tabs_[i].tip, this);
            }
            else
            {
                QToolTip::hideText();
            }
            return true;
        }
        if(event->type() == QEvent::Resize)
        {
            updateGeometry();   /* the line count may change with the width */
        }
        return QWidget::event(event);
    }

private:
    struct Tab
    {
        QString  text;
        QVariant data;
        QString  tip;
    };

    bool valid(int i) const { return i >= 0 && i < count(); }

    int tabWidth(int i) const
    {
        QFont bold = font();
        bold.setBold(true);
        return QFontMetrics(bold).horizontalAdvance(tabs_[i].text) + 2 * kPad;
    }

    std::vector<QRect> layoutRects(int w) const
    {
        std::vector<QRect> rects;
        int x = 0;
        int y = 0;
        for(int i = 0; i < count(); ++i)
        {
            const int tw = tabWidth(i);
            if(x > 0 && x + tw > w)
            {
                x = 0;
                y += kHeight;
            }
            rects.push_back(QRect(x, y, tw, kHeight));
            x += tw;
        }
        return rects;
    }

    int rows(int w) const
    {
        const std::vector<QRect> rects = layoutRects(w);
        return rects.empty() ? 1 : rects.back().y() / kHeight + 1;
    }

    int tabAt(const QPoint& pos) const
    {
        const std::vector<QRect> rects = layoutRects(width());
        for(int i = 0; i < count(); ++i)
        {
            if(rects[i].contains(pos))
            {
                return i;
            }
        }
        return -1;
    }

    static constexpr int kPad = 10;
    static constexpr int kHeight = 30;

    std::vector<Tab>         tabs_;
    int                      current_ = -1;
    std::function<void(int)> on_changed_;
};
