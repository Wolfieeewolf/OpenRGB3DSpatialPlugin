// SPDX-License-Identifier: GPL-2.0-or-later

#include "EffectLayerDelegate.h"
#include "PluginTheme.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>

#include <algorithm>

static constexpr int kGap = 6;
static constexpr int kGripPx = 16;
static constexpr int kButtonHeight = 20;
static constexpr int kArrowPx = 8;
static constexpr int kRemovePx = 14;

namespace
{
struct Parts
{
    QRect grip;
    QRect toggle;
    QRect text;
    QRect blend;
    QRect remove;
};
}

static QFont SmallFont(const QFont& base)
{
    QFont f = base;
    if(f.pointSizeF() > 0)
    {
        f.setPointSizeF(f.pointSizeF() * 0.85);
    }
    else
    {
        f.setPixelSize(std::max(9, (int)(f.pixelSize() * 0.85)));
    }
    return f;
}

static Parts LayoutRow(const QRect& row, const QFontMetrics& small_fm, const QString& blend)
{
    Parts parts;
    const int top = row.center().y() - kButtonHeight / 2 + 1;
    parts.grip = QRect(row.left() + 2, row.center().y() - kGripPx / 2 + 1, kGripPx, kGripPx);
    /* The wider word sets the width, so names line up whether a layer is on or off. */
    const int toggle_w = small_fm.horizontalAdvance(EffectLayerDelegate::tr("OFF")) + 12;
    parts.toggle = QRect(parts.grip.right() + 3, top, toggle_w, kButtonHeight);
    const int blend_w = small_fm.horizontalAdvance(blend) + kArrowPx + 16;
    parts.remove = QRect(row.right() - 3 - kButtonHeight, top, kButtonHeight, kButtonHeight);
    parts.blend = QRect(parts.remove.left() - 3 - blend_w, top, blend_w, kButtonHeight);
    const int text_left = parts.toggle.right() + kGap + 3;
    parts.text = QRect(text_left, row.top(), std::max(0, parts.blend.left() - kGap - text_left), row.height());
    return parts;
}

static void PaintButton(QPainter* painter, const QRect& rect, const QPalette& pal, bool accent)
{
    painter->setPen(QPen(accent ? PluginTheme::Accent(pal) : PluginTheme::Line(pal, 90, 90), 1.0));
    painter->setBrush(accent ? PluginTheme::WithAlpha(PluginTheme::Accent(pal), PluginTheme::IsDark(pal) ? 70 : 45)
                             : QColor(Qt::transparent));
    painter->drawRoundedRect(QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5), 4.0, 4.0);
}

void EffectLayerDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    painter->save();
    const QPalette& pal = option.palette;
    const bool enabled = index.data(RoleEnabled).toBool();
    const QString blend = index.data(RoleBlend).toString();
    PluginTheme::PaintListRow(*painter, option);
    painter->setRenderHint(QPainter::Antialiasing, true);

    const QFont small = SmallFont(option.font);
    const QFontMetrics small_fm(small);
    const Parts parts = LayoutRow(option.rect, small_fm, blend);
    const QColor text = pal.color(QPalette::WindowText);
    const QColor muted = PluginTheme::MutedText(pal);

    PluginTheme::MakeIcon(PluginTheme::Icon::Grip, pal, kGripPx).paint(painter, parts.grip);

    painter->setFont(small);
    PaintButton(painter, parts.toggle, pal, enabled);
    painter->setPen(enabled ? text : muted);
    painter->drawText(parts.toggle, Qt::AlignCenter, enabled ? tr("ON") : tr("OFF"));

    PaintButton(painter, parts.blend, pal, false);
    painter->setPen(enabled ? text : muted);
    painter->drawText(parts.blend.adjusted(6, 0, -kArrowPx - 6, 0), Qt::AlignVCenter | Qt::AlignLeft, blend);
    QStyleOption arrow;
    arrow.palette = pal;
    arrow.state = QStyle::State_Enabled;
    arrow.rect = QRect(parts.blend.right() - kArrowPx - 4, parts.blend.center().y() - kArrowPx / 2 + 1, kArrowPx, kArrowPx);
    QStyle* style = option.widget ? option.widget->style() : QApplication::style();
    style->drawPrimitive(QStyle::PE_IndicatorArrowDown, &arrow, painter, option.widget);

    const QRect minus(parts.remove.center().x() - kRemovePx / 2 + 1, parts.remove.center().y() - kRemovePx / 2 + 1,
                      kRemovePx, kRemovePx);
    PluginTheme::MakeIcon(PluginTheme::Icon::Remove, pal, kRemovePx).paint(painter, minus);

    const QFontMetrics fm(option.font);
    const int block = fm.height() + small_fm.height();
    const int top = parts.text.top() + (parts.text.height() - block) / 2;
    painter->setFont(option.font);
    painter->setPen(enabled ? text : muted);
    painter->drawText(QRect(parts.text.left(), top, parts.text.width(), fm.height()), Qt::AlignVCenter | Qt::AlignLeft,
                      fm.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, parts.text.width()));
    painter->setFont(small);
    painter->setPen(muted);
    painter->drawText(QRect(parts.text.left(), top + fm.height(), parts.text.width(), small_fm.height()),
                      Qt::AlignVCenter | Qt::AlignLeft,
                      small_fm.elidedText(index.data(RoleZone).toString(), Qt::ElideRight, parts.text.width()));
    painter->restore();
}

QSize EffectLayerDelegate::sizeHint(const QStyleOptionViewItem& /*option*/, const QModelIndex& /*index*/) const
{
    return QSize(0, PluginTheme::kLayerRowHeight);
}

bool EffectLayerDelegate::editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                                      const QModelIndex& index)
{
    if(event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::MouseButtonDblClick)
    {
        QMouseEvent* mouse = static_cast<QMouseEvent*>(event);
        if(mouse->button() == Qt::LeftButton)
        {
            const Parts parts = LayoutRow(option.rect, QFontMetrics(SmallFont(option.font)),
                                          index.data(RoleBlend).toString());
            const QPoint pos = mouse->position().toPoint();
            /* A quick second click on a button is just another click, not the row's double-click. */
            const bool released = event->type() == QEvent::MouseButtonRelease;
            if(parts.remove.contains(pos))
            {
                /* The next layer slides under the mouse: a double click must not remove that one too. */
                if(released && remove_pressed_)
                {
                    since_remove_.start();
                    emit removeClicked(index.row());
                }
                remove_pressed_ = event->type() == QEvent::MouseButtonPress
                                  && (!since_remove_.isValid() || since_remove_.elapsed() > QApplication::doubleClickInterval());
                return true;
            }
            remove_pressed_ = false;
            if(event->type() == QEvent::MouseButtonPress)
            {
                /* Pressing the other buttons selects the row as usual. */
                return QStyledItemDelegate::editorEvent(event, model, option, index);
            }
            if(parts.toggle.contains(pos))
            {
                if(released)
                {
                    emit toggleClicked(index.row());
                }
                return true;
            }
            if(parts.blend.contains(pos) && option.widget)
            {
                if(released)
                {
                    emit blendClicked(index.row(), option.widget->mapToGlobal(parts.blend.bottomLeft()));
                }
                return true;
            }
        }
    }
    return QStyledItemDelegate::editorEvent(event, model, option, index);
}
